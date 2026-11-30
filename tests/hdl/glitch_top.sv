// `pulse` is constantly 0 in a flattened design. With the inverter in its own
// module the new clock level arrives before the inverted one, so the engine may
// see a short pulse. Used to document that limitation.
module inverter (
    input  logic a,
    output logic y
);
    assign y = ~a;
endmodule

module glitch_top (
    input  logic       clk,
    output logic [7:0] pulses
);
    logic inverted, pulse;

    inverter u_inv (.a(clk), .y(inverted));

    assign pulse = clk & inverted;

    always_ff @(posedge pulse) pulses <= pulses + 8'd1;
endmodule
