// Greets, then sends every received byte back (8 data bits, no parity).
// With 16 clocks per bit a clock of 1.8432 MHz gives 115200 baud.
module uart_echo #(
    parameter int CLKS_PER_BIT = 16
) (
    input  logic       clk,
    input  logic       rst,
    input  logic       rx,
    output logic       tx,
    output logic [7:0] last    // the byte received last
);
    // ------------------------------------------------------------- receiver
    logic        rx_meta, rx_sync;
    logic        receiving;
    logic [15:0] rx_count;
    logic [3:0]  rx_bit;
    logic [7:0]  rx_shift;
    logic        received;

    always_ff @(posedge clk) begin
        rx_meta  <= rx;
        rx_sync  <= rx_meta;
        received <= 1'b0;
        if (rst) begin
            receiving <= 1'b0;
            last      <= 8'h00;
        end else if (!receiving) begin
            if (!rx_sync) begin
                receiving <= 1'b1;
                rx_count  <= 16'(CLKS_PER_BIT / 2);  // to the middle of the bit
                rx_bit    <= 4'd0;
            end
        end else if (rx_count != 16'(CLKS_PER_BIT - 1)) begin
            rx_count <= rx_count + 16'd1;
        end else begin
            rx_count <= 16'd0;
            rx_bit   <= rx_bit + 4'd1;
            if (rx_bit == 4'd9) begin                // stop bit
                receiving <= 1'b0;
                if (rx_sync) begin
                    received <= 1'b1;
                    last     <= rx_shift;
                end
            end else if (rx_bit != 4'd0) begin
                rx_shift <= {rx_sync, rx_shift[7:1]};
            end
        end
    end

    // ------------------------------------------------- bytes waiting to be sent
    logic [7:0] fifo [0:63];
    logic [5:0] head, tail;

    logic [7:0] greeting [0:15];
    logic [4:0] greeted;                              // characters of it sent
    initial begin
        greeting[0]  = "H"; greeting[1]  = "e"; greeting[2]  = "l"; greeting[3]  = "l";
        greeting[4]  = "o"; greeting[5]  = " "; greeting[6]  = "f"; greeting[7]  = "r";
        greeting[8]  = "o"; greeting[9]  = "m"; greeting[10] = " "; greeting[11] = "H";
        greeting[12] = "D"; greeting[13] = "L"; greeting[14] = "!"; greeting[15] = 8'h0a;
    end

    // ---------------------------------------------------------- transmitter
    logic [9:0]  tx_shift;
    logic [15:0] tx_count;
    logic [3:0]  tx_left;                             // bits of the frame left

    assign tx = (tx_left == 4'd0) ? 1'b1 : tx_shift[0];

    wire greet = !greeted[4];
    wire queued = head != tail;

    always_ff @(posedge clk) begin
        if (received) begin
            fifo[head] <= last;
            head       <= head + 6'd1;
        end
        if (rst) begin
            head    <= 6'd0;
            tail    <= 6'd0;
            greeted <= 5'd0;
            tx_left <= 4'd0;
        end else if (tx_left != 4'd0) begin
            if (tx_count != 16'(CLKS_PER_BIT - 1)) begin
                tx_count <= tx_count + 16'd1;
            end else begin
                tx_count <= 16'd0;
                tx_shift <= {1'b1, tx_shift[9:1]};
                tx_left  <= tx_left - 4'd1;
            end
        end else if (greet || queued) begin
            tx_shift <= {1'b1, greet ? greeting[greeted[3:0]] : fifo[tail], 1'b0};
            tx_left  <= 4'd10;
            tx_count <= 16'd0;
            if (greet) greeted <= greeted + 5'd1;
            else       tail    <= tail + 6'd1;
        end
    end
endmodule
