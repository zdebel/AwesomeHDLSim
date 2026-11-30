// Benchmark pipeline stage. ROUNDS scales the amount of logic per module.
// The output is combinational logic after the register on purpose.
module stage #(
    parameter int ROUNDS = 1
) (
    input  logic        clk,
    input  logic [31:0] d,
    output logic [31:0] q
);
    logic [31:0] mix;
    logic [31:0] r;

    always_comb begin
        mix = d;
        for (int i = 0; i < ROUNDS; i++) begin
            mix = mix ^ (mix << 13);
            mix = mix ^ (mix >> 17);
            mix = mix + 32'h9e3779b9 + 32'(i);
        end
    end

    always_ff @(posedge clk) r <= mix;

    assign q = r ^ 32'h0000ffff;
endmodule
