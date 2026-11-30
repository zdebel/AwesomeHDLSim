// The clock of the second register passes through a child module. Both registers
// still see the same edge, so q_b must receive the old value of q_a.
module race_top (
    input  logic       clk,
    input  logic [7:0] d,
    output logic [7:0] q_a,
    output logic [7:0] q_b
);
    logic gclk;

    clkbuf u_buf (.clk_in(clk), .clk_out(gclk));

    always_ff @(posedge clk)  q_a <= d;
    always_ff @(posedge gclk) q_b <= q_a;
endmodule
