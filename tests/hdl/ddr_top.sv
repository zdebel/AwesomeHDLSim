// Logic on both clock edges: data captured on each edge and put out again with a
// multiplexer switched by the clock, plus a falling-edge register one level up.
module ddr_capture (
    input  logic       clk,
    input  logic [7:0] d,
    output logic [7:0] rise_q,
    output logic [7:0] fall_q
);
    always_ff @(posedge clk) rise_q <= d;
    always_ff @(negedge clk) fall_q <= d;
endmodule

module ddr_mux (
    input  logic       clk,
    input  logic [7:0] high,
    input  logic [7:0] low,
    output logic [7:0] q
);
    assign q = clk ? high : low;
endmodule

module ddr_top (
    input  logic        clk,
    input  logic [7:0]  d,
    output logic [7:0]  rise_q,
    output logic [7:0]  fall_q,
    output logic [7:0]  serial,
    output logic [15:0] edges,
    output logic [15:0] pair
);
    ddr_capture u_in (.clk(clk), .d(d), .rise_q(rise_q), .fall_q(fall_q));
    ddr_mux u_out (.clk(clk), .high(rise_q), .low(fall_q), .q(serial));

    logic [15:0] rises = '0, falls = '0;
    always_ff @(posedge clk) rises <= rises + 16'd1;
    always_ff @(negedge clk) falls <= falls + 16'd1;
    assign edges = rises + falls;

    always_ff @(negedge clk) pair <= {rise_q, d};
endmodule
