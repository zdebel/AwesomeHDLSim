// A small computer: a 65C02 with 16 KB of RAM, 8 KB of ROM and a TMS9918A
// video processor.
//
//   $0000-$3FFF  RAM
//   $8000        video processor, data port
//   $8001        video processor, control port
//   $8010        buttons: left, right, up, down, fire (bits 0 to 4)
//   $8020        LEDs
//   $E000-$FFFF  ROM, from program.hex
module computer (
    input  logic        clk,        // 12.5 MHz: CPU and video
    input  logic        rst,
    input  logic [4:0]  buttons,
    output logic [7:0]  leds,
    output logic        hsync,
    output logic        vsync,
    output logic [11:0] rgb
);
    logic [15:0] address;
    logic [7:0]  from_cpu, to_cpu, from_vdp;
    logic        write, read, irq;

    logic [7:0] ram [0:16383];
    logic [7:0] rom [0:8191];
    initial $readmemh("program.hex", rom);
    initial leds = 8'h00;

    wire in_ram = address[15:14] == 2'b00;
    wire in_vdp = address[15:1] == 15'h4000;          // $8000, $8001
    wire in_rom = address[15:13] == 3'b111;

    always_comb begin
        to_cpu = 8'h00;
        if (in_ram) to_cpu = ram[address[13:0]];
        else if (in_rom) to_cpu = rom[address[12:0]];
        else if (in_vdp) to_cpu = from_vdp;
        else if (address == 16'h8010) to_cpu = {3'b000, buttons};
        else if (address == 16'h8020) to_cpu = leds;
    end

    always_ff @(posedge clk) begin
        if (write && in_ram) ram[address[13:0]] <= from_cpu;
        if (write && address == 16'h8020) leds <= from_cpu;
    end

    cpu65c02 cpu (
        .clk(clk), .rst(rst), .irq(irq), .nmi(1'b0),
        .addr(address), .dout(from_cpu), .write(write), .read(read), .din(to_cpu),
        .fetch()
    );

    tms9918 vdp (
        .clk(clk),
        .mode(address[0]), .write(write && in_vdp), .read(read && in_vdp),
        .din(from_cpu), .dout(from_vdp), .irq(irq),
        .hsync(hsync), .vsync(vsync), .rgb(rgb)
    );
endmodule
