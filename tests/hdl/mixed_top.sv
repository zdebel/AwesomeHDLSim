// SystemVerilog instantiating a VHDL entity.
module mixed_top (
    input  logic clk,
    input  logic button,
    output logic clean
);
    debounce u_debounce (.clk(clk), .din(button), .dout(clean));
endmodule
