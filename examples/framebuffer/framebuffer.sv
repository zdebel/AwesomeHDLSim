// Draws a 64x48 picture into video memory, one RGB332 pixel per clock: red grows
// to the right, green downwards, and a blue diagonal crosses it. Open the Memory
// tab to see it.
module framebuffer (
    input  logic       clk,
    input  logic       rst,
    output logic       done,
    output logic [7:0] pixel     // the pixel at the writing position
);
    logic [5:0] x, y;
    logic [7:0] vram [0:3071];

    wire [11:0] address = {y, x};
    wire [7:0]  color = {x[5:3], y[5:3], (x == y) ? 2'b11 : 2'b00};

    always_ff @(posedge clk) begin
        if (rst) begin
            x    <= 6'd0;
            y    <= 6'd0;
            done <= 1'b0;
        end else if (!done) begin
            vram[address] <= color;
            x <= x + 6'd1;
            if (x == 6'd63) begin
                y <= y + 6'd1;
                if (y == 6'd47) done <= 1'b1;
            end
        end
        pixel <= vram[address];
    end
endmodule
