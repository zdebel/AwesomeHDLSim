// Shows a light pattern read from a memory that has no contents in the source: a
// ROM component of the board fills it from pattern.hex.
module rom_leds (
    input  logic       clk,
    input  logic       rst,
    output logic [7:0] leds
);
    logic [7:0] pattern [0:15];
    logic [3:0] step;

    always_ff @(posedge clk) begin
        if (rst) step <= 4'd0;
        else     step <= step + 4'd1;
    end

    assign leds = pattern[step];
endmodule
