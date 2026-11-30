// A toy to play with. A ball bounces over the LED matrix and a light runs along
// the LEDs; the slider sets how fast. The button counts on the display, the
// switches choose the trail the ball leaves. Run it with a clock of 1 kHz.
module playground (
    input  logic       clk,
    input  logic       rst,
    input  logic       button,   // counts on the display
    input  logic [7:0] speed,    // 0 slow ... 255 fast
    input  logic       trail,    // keep the last two positions of the ball lit
    input  logic       freeze,   // stop the ball
    output logic [7:0] leds,
    output logic [7:0] seg,      // two multiplexed digits
    output logic [1:0] sel,
    output logic [7:0] row,      // 8x8 matrix, scanned by rows
    output logic [7:0] col
);
    // ------------------------------------------------------------------ pace
    // A step of the animation every 40 to 295 cycles.
    logic [8:0] wait_count;
    wire  [8:0] period = 9'd295 - {1'b0, speed};
    wire        tick = wait_count >= period;

    always_ff @(posedge clk) begin
        if (rst || tick) wait_count <= 9'd0;
        else             wait_count <= wait_count + 9'd1;
    end

    // ------------------------------------------------------------- the ball
    logic [2:0] x, y, x1, y1, x2, y2;
    logic       right, down;

    always_ff @(posedge clk) begin
        if (rst) begin
            x <= 3'd1; y <= 3'd3; right <= 1'b1; down <= 1'b1;
            x1 <= 3'd1; y1 <= 3'd3; x2 <= 3'd1; y2 <= 3'd3;
        end else if (tick && !freeze) begin
            x1 <= x;  y1 <= y;
            x2 <= x1; y2 <= y1;
            if (right) begin
                x <= x + 3'd1;
                if (x == 3'd6) right <= 1'b0;
            end else begin
                x <= x - 3'd1;
                if (x == 3'd1) right <= 1'b1;
            end
            // Not square to the other axis, so that the path varies.
            if (down) begin
                y <= y + 3'd1;
                if (y == 3'd6) down <= 1'b0;
            end else begin
                y <= y - 3'd1;
                if (y == 3'd1) down <= 1'b1;
            end
        end
    end

    // One row per cycle.
    logic [2:0] scan;
    always_ff @(posedge clk) scan <= scan + 3'd1;

    always_comb begin
        row = 8'd1 << scan;
        col = 8'd0;
        if (scan == y) col[x] = 1'b1;
        if (trail && scan == y1) col[x1] = 1'b1;
        if (trail && scan == y2) col[x2] = 1'b1;
    end

    // ------------------------------------------------------- the running light
    logic [2:0] position;
    logic       back;
    always_ff @(posedge clk) begin
        if (rst) begin
            position <= 3'd0; back <= 1'b0;
        end else if (tick) begin
            position <= back ? position - 3'd1 : position + 3'd1;
            if (!back && position == 3'd6) back <= 1'b1;
            if (back && position == 3'd1) back <= 1'b0;
        end
    end
    assign leds = 8'd1 << position;

    // ------------------------------------------------------ counting presses
    // The button is sampled every 8 cycles, which also takes out its bounce.
    logic       sampled, previous;
    logic [3:0] ones, tens;

    always_ff @(posedge clk) begin
        if (scan == 3'd0) sampled <= button;
        previous <= sampled;
        if (rst) begin
            ones <= 4'd0; tens <= 4'd0;
        end else if (sampled && !previous) begin
            if (ones == 4'd9) begin
                ones <= 4'd0;
                tens <= (tens == 4'd9) ? 4'd0 : tens + 4'd1;
            end else begin
                ones <= ones + 4'd1;
            end
        end
    end

    // Digit 0 is the left one on the display.
    assign sel = scan[0] ? 2'b01 : 2'b10;
    wire [3:0] digit = scan[0] ? ones : tens;

    always_comb begin
        case (digit)
            4'd0: seg = 8'h3f; 4'd1: seg = 8'h06; 4'd2: seg = 8'h5b; 4'd3: seg = 8'h4f;
            4'd4: seg = 8'h66; 4'd5: seg = 8'h6d; 4'd6: seg = 8'h7d; 4'd7: seg = 8'h07;
            4'd8: seg = 8'h7f; 4'd9: seg = 8'h6f; default: seg = 8'h00;
        endcase
    end
endmodule
