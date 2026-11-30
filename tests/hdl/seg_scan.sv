// A two digit multiplexed display driver: the digits of a counter are shown one
// after the other on shared segment lines.
module seg_scan (
    input  logic       clk,
    input  logic       rst,
    output logic [7:0] seg,
    output logic [1:0] sel
);
    logic [15:0] ticks;
    always_ff @(posedge clk) begin
        if (rst) ticks <= '0;
        else     ticks <= ticks + 16'd1;
    end

    // One digit per two clock cycles; the value changes every 4096.
    assign sel = ticks[1] ? 2'b10 : 2'b01;
    logic [3:0] digit;
    assign digit = ticks[1] ? ticks[15:12] : 4'd7;

    always_comb begin
        case (digit)
            4'h0: seg = 8'h3f; 4'h1: seg = 8'h06; 4'h2: seg = 8'h5b; 4'h3: seg = 8'h4f;
            4'h4: seg = 8'h66; 4'h5: seg = 8'h6d; 4'h6: seg = 8'h7d; 4'h7: seg = 8'h07;
            4'h8: seg = 8'h7f; 4'h9: seg = 8'h6f; 4'ha: seg = 8'h77; 4'hb: seg = 8'h7c;
            4'hc: seg = 8'h39; 4'hd: seg = 8'h5e; 4'he: seg = 8'h79; default: seg = 8'h71;
        endcase
    end
endmodule
