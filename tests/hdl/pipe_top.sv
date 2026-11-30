// Eight chained pipeline stages.
module pipe_top #(
    parameter int ROUNDS = 1
) (
    input  logic        clk,
    input  logic [31:0] d,
    output logic [31:0] q
);
    logic [31:0] c1, c2, c3, c4, c5, c6, c7;

    stage #(.ROUNDS(ROUNDS)) u0 (.clk(clk), .d(d),  .q(c1));
    stage #(.ROUNDS(ROUNDS)) u1 (.clk(clk), .d(c1), .q(c2));
    stage #(.ROUNDS(ROUNDS)) u2 (.clk(clk), .d(c2), .q(c3));
    stage #(.ROUNDS(ROUNDS)) u3 (.clk(clk), .d(c3), .q(c4));
    stage #(.ROUNDS(ROUNDS)) u4 (.clk(clk), .d(c4), .q(c5));
    stage #(.ROUNDS(ROUNDS)) u5 (.clk(clk), .d(c5), .q(c6));
    stage #(.ROUNDS(ROUNDS)) u6 (.clk(clk), .d(c6), .q(c7));
    stage #(.ROUNDS(ROUNDS)) u7 (.clk(clk), .d(c7), .q(q));
endmodule
