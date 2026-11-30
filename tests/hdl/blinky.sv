// Free-running counter whose MSB drives an LED.
module blinky #(
    parameter int WIDTH = 4
) (
    input  logic clk,
    input  logic rst,
    output logic led
);
    logic [WIDTH-1:0] count;

    always_ff @(posedge clk) begin
        if (rst) count <= '0;
        else     count <= count + 1'b1;
    end

    assign led = count[WIDTH-1];
endmodule
