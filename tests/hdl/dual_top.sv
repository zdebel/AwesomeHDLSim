// Processes on both clock edges, "@(edge clk)": feedback, initial values, enable,
// asynchronous set and reset, partial assignment, a memory read, feedback through
// a child module, and single edge registers that sample the results.
module dual_child (
    input  logic       clk,
    input  logic [7:0] d,
    output logic [7:0] q = 8'd1
);
    always @(edge clk) q <= q + d;
endmodule

module dual_top (
    input  logic       clk,
    input  logic       rst,       // asynchronous, active high
    input  logic       set_n,     // asynchronous, active low
    input  logic       clear,     // synchronous
    input  logic       en,
    input  logic [7:0] d,
    output logic [7:0] count,
    output logic [7:0] acc,
    output logic [7:0] with_rst,
    output logic [7:0] with_set,
    output logic [7:0] split,
    output logic [7:0] looked_up,
    output logic [7:0] child_q,
    output logic [7:0] feedback,
    output logic [7:0] seen_rise,
    output logic [7:0] seen_fall,
    output logic [7:0] stored,
    output logic [7:0] spelled_out
);
    logic [7:0] counter = 8'd5;
    always @(edge clk) counter <= counter + 8'd1;
    assign count = counter;

    always @(edge clk)
        if (clear)   acc <= 8'd0;
        else if (en) acc <= acc + d;

    always @(edge clk or posedge rst)
        if (rst) with_rst <= 8'd3;
        else     with_rst <= with_rst + d;

    always @(edge clk or negedge set_n)
        if (!set_n) with_set <= 8'hf0;
        else        with_set <= with_set ^ d;

    always @(edge clk) split[3:0] <= split[3:0] + d[3:0];
    always @(edge clk) split[7:4] <= split[3:0];

    logic [7:0] squares [0:15];
    initial for (int i = 0; i < 16; i++) squares[i] = 8'(i * i);
    always @(edge clk) looked_up <= squares[counter[3:0]];

    dual_child u_child (.clk(clk), .d(feedback), .q(child_q));
    always @(edge clk) feedback <= child_q ^ d;

    // Memory written on both edges; the later write wins at equal addresses.
    logic [7:0] ram [0:7];
    initial for (int i = 0; i < 8; i++) ram[i] = 8'd0;
    always @(edge clk) begin
        if (en)    ram[d[2:0]] <= d;
        if (clear) ram[counter[2:0]] <= counter;
    end
    assign stored = ram[d[5:3]];

    // The same thing as "@(edge clk)", written with the two edges.
    always @(posedge clk or
             negedge clk) spelled_out <= spelled_out + 8'd3;

    always @(posedge clk) seen_rise <= counter;
    always @(negedge clk) seen_fall <= counter;
endmodule
