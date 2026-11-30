// Synchronous-write, synchronous-read memory used to test debug access.
module ram (
    input  logic       clk,
    input  logic       we,
    input  logic [7:0] addr,
    input  logic [7:0] wdata,
    output logic [7:0] rdata
);
    logic [7:0] mem [0:255];

    initial begin
        for (int i = 0; i < 256; i++) mem[i] = 8'(255 - i);
    end

    always_ff @(posedge clk) begin
        if (we) mem[addr] <= wdata;
        rdata <= mem[addr];
    end
endmodule
