// Three levels: deep_top -> mid (two instances) -> counter. Values cross every
// boundary combinationally and through registers in both directions.
module mid (
    input  logic       clk,
    input  logic       rst,
    input  logic [3:0] offset,
    output logic [3:0] low,
    output logic [3:0] mix
);
    logic [3:0] previous;

    counter #(.WIDTH(4)) u_c (.clk(clk), .rst(rst), .q(low));

    always_ff @(posedge clk) previous <= low;

    assign mix = (previous ^ low) + offset;
endmodule

module deep_top (
    input  logic       clk,
    input  logic       rst,
    input  logic [3:0] in,
    output logic [3:0] mix_x,
    output logic [3:0] mix_y,
    output logic [7:0] total
);
    logic [3:0] low_x, low_y;

    mid u_x (.clk(clk), .rst(rst), .offset(in), .low(low_x), .mix(mix_x));
    // The second instance depends combinationally on the first one.
    mid u_y (.clk(clk), .rst(rst | (low_x == 4'd11)), .offset(mix_x), .low(low_y), .mix(mix_y));

    always_ff @(posedge clk) begin
        if (rst) total <= '0;
        else     total <= total + {low_y, mix_y};
    end
endmodule
