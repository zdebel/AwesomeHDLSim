// A video processor compatible with the TMS9918A: 16 KB of video memory, a tile
// background (Graphics I and II), 32 sprites with at most four on a line,
// collision and frame flags, and an interrupt. The text and multicolor modes are
// not implemented.
//
// The picture leaves as VGA, 640x480, from a clock of 12.5 MHz: half the VGA
// pixel rate, so every clock is two pixels wide. The 256x192 picture of the chip
// is doubled to 512x384 and framed in the backdrop color.
module tms9918 (
    input  logic        clk,
    // The CPU side: mode 0 is the data port, mode 1 the control port.
    input  logic        mode,
    input  logic        write,
    input  logic        read,
    input  logic [7:0]  din,
    output logic [7:0]  dout,
    output logic        irq,
    // The monitor.
    output logic        hsync,
    output logic        vsync,
    output logic [11:0] rgb
);
    logic [7:0] vram [0:16383];
    logic [7:0] regs [0:7];

    logic        flag_frame, flag_fifth, flag_collision;
    logic [4:0]  fifth_number;
    logic        second;         // the next control byte completes a command
    logic [7:0]  first;
    logic [13:0] pointer;
    logic [7:0]  read_ahead;

    // ------------------------------------------------------------ timing
    logic [8:0] h;               // 400 clocks a line
    logic [9:0] v;               // 525 lines a frame

    initial begin
        for (int i = 0; i < 8; i++) regs[i] = 8'h00;
        flag_frame = 0; flag_fifth = 0; flag_collision = 0; fifth_number = 0;
        second = 0; first = 0; pointer = 0; read_ahead = 0; h = 0; v = 0;
    end

    wire line_end = h == 9'd399;
    always_ff @(posedge clk) begin
        h <= line_end ? 9'd0 : h + 9'd1;
        if (line_end) v <= (v == 10'd524) ? 10'd0 : v + 10'd1;
    end

    // The chip's picture: columns 32..287 and lines 48..431 (two per line).
    wire       in_picture = h >= 9'd32 && h < 9'd288 && v >= 10'd48 && v < 10'd432;
    wire [7:0] px = 8'(h - 9'd32);
    wire [9:0] from_top = v - 10'd48;
    wire [7:0] py = from_top[8:1];

    // ------------------------------------------------------------ background
    wire        graphics2 = regs[0][1];
    wire [13:0] name_address = {regs[2][3:0], py[7:3], px[7:3]};
    wire [7:0]  name = vram[name_address];
    // In Graphics II every third of the screen has patterns of its own.
    wire [9:0]  tile = {py[7:6], name};
    wire [13:0] pattern_address =
        graphics2 ? {regs[4][2], tile & {regs[4][1:0], 8'hff}, py[2:0]}
                  : {regs[4][2:0], name, py[2:0]};
    wire [13:0] color_address =
        graphics2 ? {regs[3][7], tile & {regs[3][6:0], 3'b111}, py[2:0]}
                  : {regs[3], 1'b0, name[7:3]};
    wire [7:0]  pattern = vram[pattern_address];
    wire [7:0]  colors = vram[color_address];
    wire [3:0]  background = pattern[3'd7 - px[2:0]] ? colors[7:4] : colors[3:0];

    // ------------------------------------------------------------ sprites
    // While one line is shown, the sprites of the next are drawn into the other
    // of two line buffers. An entry holds {covered, color}.
    logic [4:0] line_a [0:255];
    logic [4:0] line_b [0:255];

    typedef enum logic [2:0] {IDLE, GET_Y, GET_X, GET_NAME, GET_COLOR, GET_LEFT,
                              GET_RIGHT, DRAW} sprite_state_t;
    sprite_state_t sprite_state;
    logic [4:0]  number;         // of the sprite looked at
    logic [2:0]  on_line;        // sprites found on the line
    logic [7:0]  target;         // the line being drawn
    logic        into_b;         // the buffer being drawn into
    logic [4:0]  row;            // within the sprite pattern
    logic [7:0]  sprite_x, sprite_name;
    logic [3:0]  sprite_color;
    logic        early;
    logic [15:0] bits;
    logic [5:0]  column;

    initial begin
        sprite_state = IDLE; number = 0; on_line = 0; target = 0; into_b = 0; row = 0;
        sprite_x = 0; sprite_name = 0; sprite_color = 0; early = 0; bits = 0; column = 0;
    end

    wire big = regs[1][1];
    wire magnify = regs[1][0];
    wire [5:0] size = (big ? 6'd16 : 6'd8) << magnify;    // on screen

    wire [13:0] attribute = {regs[5][6:0], number, 2'b00};
    wire [7:0]  sprite_name_masked = big ? {sprite_name[7:2], 2'b00} : sprite_name;
    wire [13:0] shape = {regs[6][2:0], sprite_name_masked, 3'b000} + {9'd0, row};
    logic [13:0] sprite_address;
    always_comb begin
        case (sprite_state)
            GET_X:     sprite_address = attribute + 14'd1;
            GET_NAME:  sprite_address = attribute + 14'd2;
            GET_COLOR: sprite_address = attribute + 14'd3;
            GET_LEFT:  sprite_address = shape;
            GET_RIGHT: sprite_address = shape + 14'd16;
            default:   sprite_address = attribute;
        endcase
    end
    wire [7:0] sprite_byte = vram[sprite_address];

    // A sprite at Y covers the lines from Y + 1 on, wrapping at 256.
    wire [7:0] below = target - sprite_byte - 8'd1;
    wire       covers = below < {2'b00, size};

    // The pixel being drawn.
    wire [5:0]        source = magnify ? {1'b0, column[5:1]} : column;
    wire              dot = bits[4'd15 - source[3:0]];
    wire signed [10:0] at = $signed({3'b000, sprite_x}) - (early ? 11'sd32 : 11'sd0) +
                            $signed({5'd0, column});
    wire              visible = at >= 0 && at < 11'sd256;
    wire              plot = sprite_state == DRAW && dot && visible;
    wire [4:0]        there = into_b ? line_b[at[7:0]] : line_a[at[7:0]];
    // The sprite with the lowest number wins; a transparent one lets others show.
    wire [4:0]        combined = {1'b1, (there[3:0] != 4'd0) ? there[3:0] : sprite_color};

    // Lines 46, 48, ... 428 prepare the 192 lines of the picture.
    wire prepare = h == 9'd0 && !v[0] && v >= 10'd46 && v < 10'd430;
    wire [9:0] prepared = v - 10'd46;

    always_ff @(posedge clk) begin
        if (prepare) begin
            target <= prepared[8:1];
            into_b <= prepared[1];
            number <= 5'd0;
            on_line <= 3'd0;
            sprite_state <= regs[1][6] ? GET_Y : IDLE;
        end else begin
            case (sprite_state)
                GET_Y: begin
                    if (sprite_byte == 8'hd0) begin
                        sprite_state <= IDLE;                 // ends the list
                    end else if (covers) begin
                        if (on_line == 3'd4) begin
                            sprite_state <= IDLE;
                        end else begin
                            on_line <= on_line + 3'd1;
                            row <= magnify ? below[5:1] : below[4:0];
                            sprite_state <= GET_X;
                        end
                    end else if (number == 5'd31) begin
                        sprite_state <= IDLE;
                    end else begin
                        number <= number + 5'd1;
                    end
                end
                GET_X:    begin sprite_x <= sprite_byte;    sprite_state <= GET_NAME; end
                GET_NAME: begin sprite_name <= sprite_byte; sprite_state <= GET_COLOR; end
                GET_COLOR: begin
                    sprite_color <= sprite_byte[3:0];
                    early <= sprite_byte[7];
                    sprite_state <= GET_LEFT;
                end
                GET_LEFT: begin
                    bits <= {sprite_byte, 8'h00};
                    column <= 6'd0;
                    sprite_state <= big ? GET_RIGHT : DRAW;
                end
                GET_RIGHT: begin bits[7:0] <= sprite_byte; sprite_state <= DRAW; end
                DRAW: begin
                    if (column == size - 6'd1) begin
                        number <= number + 5'd1;
                        sprite_state <= (number == 5'd31) ? IDLE : GET_Y;
                    end
                    column <= column + 6'd1;
                end
                default: ;
            endcase
        end
    end

    // Each buffer is written by the drawing, or emptied behind the display on the
    // second of its two lines.
    wire shows_b = from_top[1];
    wire erase = in_picture && from_top[0];
    wire write_a = (plot && !into_b) || (erase && !shows_b);
    wire write_b = (plot && into_b) || (erase && shows_b);

    always_ff @(posedge clk) begin
        if (write_a) line_a[(plot && !into_b) ? at[7:0] : px] <=
            (plot && !into_b) ? combined : 5'd0;
        if (write_b) line_b[(plot && into_b) ? at[7:0] : px] <=
            (plot && into_b) ? combined : 5'd0;
    end

    // ------------------------------------------------------------ the CPU
    assign dout = mode ? {flag_frame, flag_fifth, flag_collision, fifth_number} : read_ahead;
    assign irq = flag_frame && regs[1][5];

    wire status_read = read && mode;
    wire data_read = read && !mode;
    wire data_write = write && !mode;
    wire control_write = write && mode;
    wire frame_done = h == 9'd0 && v == 10'd432;

    always_ff @(posedge clk) begin
        if (data_write) vram[pointer] <= din;

        if (control_write) begin
            if (!second) begin
                first <= din;
                second <= 1'b1;
            end else begin
                second <= 1'b0;
                if (din[7]) begin
                    regs[din[2:0]] <= first;
                end else if (din[6]) begin                 // set up writing
                    pointer <= {din[5:0], first};
                end else begin                             // set up reading
                    read_ahead <= vram[{din[5:0], first}];
                    pointer <= {din[5:0], first} + 14'd1;
                end
            end
        end
        if (data_read) begin
            read_ahead <= vram[pointer];
            pointer <= pointer + 14'd1;
            second <= 1'b0;
        end
        if (data_write) begin
            read_ahead <= din;
            pointer <= pointer + 14'd1;
            second <= 1'b0;
        end

        // The flags stay until the status is read.
        if (status_read) begin
            flag_frame <= 1'b0;
            flag_fifth <= 1'b0;
            flag_collision <= 1'b0;
            second <= 1'b0;
        end
        if (frame_done) flag_frame <= 1'b1;
        if (plot && there[4]) flag_collision <= 1'b1;
        if (sprite_state == GET_Y && sprite_byte != 8'hd0 && covers && on_line == 3'd4 &&
            !flag_fifth) begin
            flag_fifth <= 1'b1;
            fifth_number <= number;
        end
    end

    // ------------------------------------------------------------ the picture
    wire [4:0] sprite_here = shows_b ? line_b[px] : line_a[px];
    wire [3:0] backdrop = regs[7][3:0];
    logic [3:0] code;
    always_comb begin
        code = backdrop;
        if (in_picture && regs[1][6]) begin
            if (sprite_here[3:0] != 4'd0) code = sprite_here[3:0];
            else if (background != 4'd0) code = background;
        end
    end

    logic [11:0] palette;
    always_comb begin
        case (code)
            4'd2:    palette = 12'h2c4;    // medium green
            4'd3:    palette = 12'h5d7;    // light green
            4'd4:    palette = 12'h55e;    // dark blue
            4'd5:    palette = 12'h77f;    // light blue
            4'd6:    palette = 12'hd54;    // dark red
            4'd7:    palette = 12'h4ef;    // cyan
            4'd8:    palette = 12'hf55;    // medium red
            4'd9:    palette = 12'hf77;    // light red
            4'd10:   palette = 12'hdc5;    // dark yellow
            4'd11:   palette = 12'hec8;    // light yellow
            4'd12:   palette = 12'h2b3;    // dark green
            4'd13:   palette = 12'hc5b;    // magenta
            4'd14:   palette = 12'hccc;    // gray
            4'd15:   palette = 12'hfff;    // white
            default: palette = 12'h000;    // transparent and black
        endcase
    end

    // Registered together, so that picture and sync stay aligned.
    always_ff @(posedge clk) begin
        hsync <= !(h >= 9'd328 && h < 9'd376);
        vsync <= !(v >= 10'd490 && v < 10'd492);
        rgb <= (h < 9'd320 && v < 10'd480) ? palette : 12'h000;
    end
endmodule
