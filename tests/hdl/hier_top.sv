// Two instances of the same module with different parameter values.
module hier_top (
    input  logic       clk,
    input  logic       rst,
    output logic [3:0] q_a,
    output logic [7:0] q_b
);
    counter #(.WIDTH(4)) u_a (.clk(clk), .rst(rst), .q(q_a));
    counter #(.WIDTH(8)) u_b (.clk(clk), .rst(rst), .q(q_b));
endmodule
