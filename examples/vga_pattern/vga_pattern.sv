// A 640x480 test picture: eight color bars above a gray ramp, in a white frame.
// One pixel per clock; run it at 25 MHz (the standard asks for 25.175 MHz).
module vga_pattern (
    input  logic        clk,
    input  logic        rst,
    output logic        hsync,
    output logic        vsync,
    output logic [11:0] rgb      // 4 bits each of red, green and blue
);
    logic [9:0] x, y;            // 800 x 525 including blanking

    always_ff @(posedge clk) begin
        if (rst) begin
            x <= 10'd0;
            y <= 10'd0;
        end else if (x == 10'd799) begin
            x <= 10'd0;
            y <= (y == 10'd524) ? 10'd0 : y + 10'd1;
        end else begin
            x <= x + 10'd1;
        end
    end

    wire visible = x < 10'd640 && y < 10'd480;
    wire frame   = x == 10'd0 || x == 10'd639 || y == 10'd0 || y == 10'd479;

    // Bars of 80 pixels: white, yellow, cyan, green, magenta, red, blue, black.
    wire [2:0] bar = 3'(x / 10'd80);
    wire [11:0] bar_color = {{4{!bar[1]}}, {4{!bar[2]}}, {4{!bar[0]}}};
    wire [3:0] gray = 4'(x / 10'd40);

    logic [11:0] color;
    always_comb begin
        if (!visible)           color = 12'h000;
        else if (frame)         color = 12'hfff;
        else if (y < 10'd360)   color = bar_color;
        else                    color = {gray, gray, gray};
    end

    // Registered together, so that picture and sync stay aligned.
    always_ff @(posedge clk) begin
        hsync <= !(x >= 10'd656 && x < 10'd752);
        vsync <= !(y >= 10'd490 && y < 10'd492);
        rgb   <= color;
    end
endmodule
