// Combinational path that leaves the top module and re-enters it twice:
//   top logic -> u_first -> top logic -> u_second -> top logic -> out
// u_second is declared first so that source order does not match data order.
// The register at the end checks that clocked logic samples settled values.
module comb_top (
    input  logic       clk,
    input  logic [7:0] a,
    input  logic [7:0] b,
    output logic [7:0] out,
    output logic [7:0] out_q
);
    logic [7:0] x, mid, y, z;

    adder u_second (.a(y), .b(a), .sum(z));

    assign x = a ^ 8'h5a;
    adder u_first (.a(x), .b(b), .sum(mid));
    assign y   = mid ^ 8'h0f;
    assign out = z ^ 8'hc3;

    always_ff @(posedge clk) out_q <= out;
endmodule
