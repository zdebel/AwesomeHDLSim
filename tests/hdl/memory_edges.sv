// Two cases a memory must survive: one that is only written (the viewer is its
// reader), and accesses beyond the end of a memory.
module memory_edges (
    input  logic       clk,
    output logic [3:0] count,
    output logic [7:0] q
);
    logic [7:0] log_mem [0:15];    // never read by the design
    logic [7:0] small_mem [0:9];   // addressed with 0 to 15

    initial count = 4'd0;

    always_ff @(posedge clk) begin
        count            <= count + 4'd1;
        log_mem[count]   <= {4'ha, count};
        small_mem[count] <= {4'h5, count};
    end

    assign q = small_mem[count];
endmodule
