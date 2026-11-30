// A combinational loop through a module boundary, active while `en` is high.
module gated_inverter (
    input  logic a,
    input  logic en,
    output logic y
);
    assign y = en & ~a;
endmodule

module loop_top (
    input  logic en,
    output logic out
);
    logic w;

    gated_inverter u_inv (.a(w), .en(en), .y(w));

    assign out = w;
endmodule
