// A 65C02 processor: the whole instruction set of the WDC 65C02, including
// RMB/SMB/BBR/BBS, WAI and STP, decimal mode and interrupts. It is not cycle
// exact.
//
// The memory answers in the same cycle: `din` must hold the byte at `addr`
// before the next rising clock edge. `read` marks the cycles that fetch data of
// an instruction (not code), which matters for devices where reading does
// something.
module cpu65c02 (
    input  logic        clk,
    input  logic        rst,
    input  logic        irq,     // level, high requests
    input  logic        nmi,     // a rising edge requests
    output logic [15:0] addr,
    output logic [7:0]  dout,
    output logic        write,
    output logic        read,
    input  logic [7:0]  din,
    output logic        fetch    // high while an opcode is being read
);
    typedef enum logic [6:0] {
        NOP, ORA, AND, EOR, ADC, SBC, CMP, CPX, CPY, BIT, LDA, LDX, LDY, STA, STX, STY, STZ,
        ASL, LSR, ROL, ROR, INC, DEC, TSB, TRB, RMB, SMB, BBR, BBS, BRANCH,
        JMP, JMPI, JMPIX, JSR, RTS, RTI, BRK, PHA, PHX, PHY, PHP, PLA, PLX, PLY, PLP,
        CLC, SEC, CLI, SEI, CLD, SED, CLV, TAX, TXA, TAY, TYA, TSX, TXS, INX, DEX, INY, DEY,
        WAI, STP
    } op_t;

    typedef enum logic [3:0] {
        IMP, ACC, IMM, ZP, ZPX, ZPY, ABS, ABX, ABY, IZX, IZY, IZP, REL
    } mode_t;

    typedef enum logic [4:0] {
        S_FETCH, S_EXEC, S_OP, S_HI, S_PTR_LO, S_PTR_HI, S_ACCESS, S_WRITE, S_BB,
        S_PUSH, S_PULL, S_JSR_H, S_JSR_L, S_JSR_T, S_RTI_P, S_RET_L, S_RET_H,
        S_JMP_LO, S_JMP_HI, S_INT_H, S_INT_L, S_INT_P, S_VEC_L, S_VEC_H, S_WAIT, S_STOP
    } state_t;

    // ------------------------------------------------------------ registers
    logic [7:0]  a, x, y, s;
    logic        fn, fv, fd, fi, fz, fc;
    logic [15:0] pc;
    state_t      state;
    op_t         op;
    mode_t       mode;
    logic [2:0]  bit_index;      // of RMB, SMB, BBR, BBS; also the branch condition
    logic        always_taken;   // BRA
    logic [15:0] ea;             // effective address
    logic [7:0]  lo, ptr, tmp;
    logic [15:0] vector;
    logic        brk;            // the interrupt sequence belongs to BRK
    logic        nmi_seen, nmi_pending;

    initial begin
        state  = S_VEC_L;
        vector = 16'hfffc;
        a = 0; x = 0; y = 0; s = 8'hfd; pc = 0;
        fn = 0; fv = 0; fd = 0; fi = 1; fz = 0; fc = 0;
        op = NOP; mode = IMP; bit_index = 0; always_taken = 0; ea = 0; lo = 0; ptr = 0;
        tmp = 0; brk = 0; nmi_seen = 0; nmi_pending = 0;
    end

    wire [7:0] status = {fn, fv, 1'b1, brk, fd, fi, fz, fc};

    // ------------------------------------------------------------ decoding
    // Operation and addressing mode of every opcode, as a table: it simulates much
    // faster than the same logic written as a case statement. Opcodes not listed
    // are one byte NOPs.
    logic [10:0] decoder [0:255];
    initial begin
        for (int i = 0; i < 256; i++) decoder[i] = {NOP, IMP};
        decoder[8'h00] = {BRK, IMP};
        decoder[8'h01] = {ORA, IZX};
        decoder[8'h02] = {NOP, IMM};
        decoder[8'h04] = {TSB, ZP};
        decoder[8'h05] = {ORA, ZP};
        decoder[8'h06] = {ASL, ZP};
        decoder[8'h07] = {RMB, ZP};
        decoder[8'h08] = {PHP, IMP};
        decoder[8'h09] = {ORA, IMM};
        decoder[8'h0a] = {ASL, ACC};
        decoder[8'h0c] = {TSB, ABS};
        decoder[8'h0d] = {ORA, ABS};
        decoder[8'h0e] = {ASL, ABS};
        decoder[8'h0f] = {BBR, ZP};
        decoder[8'h10] = {BRANCH, REL};
        decoder[8'h11] = {ORA, IZY};
        decoder[8'h12] = {ORA, IZP};
        decoder[8'h14] = {TRB, ZP};
        decoder[8'h15] = {ORA, ZPX};
        decoder[8'h16] = {ASL, ZPX};
        decoder[8'h17] = {RMB, ZP};
        decoder[8'h18] = {CLC, IMP};
        decoder[8'h19] = {ORA, ABY};
        decoder[8'h1a] = {INC, ACC};
        decoder[8'h1c] = {TRB, ABS};
        decoder[8'h1d] = {ORA, ABX};
        decoder[8'h1e] = {ASL, ABX};
        decoder[8'h1f] = {BBR, ZP};
        decoder[8'h20] = {JSR, ABS};
        decoder[8'h21] = {AND, IZX};
        decoder[8'h22] = {NOP, IMM};
        decoder[8'h24] = {BIT, ZP};
        decoder[8'h25] = {AND, ZP};
        decoder[8'h26] = {ROL, ZP};
        decoder[8'h27] = {RMB, ZP};
        decoder[8'h28] = {PLP, IMP};
        decoder[8'h29] = {AND, IMM};
        decoder[8'h2a] = {ROL, ACC};
        decoder[8'h2c] = {BIT, ABS};
        decoder[8'h2d] = {AND, ABS};
        decoder[8'h2e] = {ROL, ABS};
        decoder[8'h2f] = {BBR, ZP};
        decoder[8'h30] = {BRANCH, REL};
        decoder[8'h31] = {AND, IZY};
        decoder[8'h32] = {AND, IZP};
        decoder[8'h34] = {BIT, ZPX};
        decoder[8'h35] = {AND, ZPX};
        decoder[8'h36] = {ROL, ZPX};
        decoder[8'h37] = {RMB, ZP};
        decoder[8'h38] = {SEC, IMP};
        decoder[8'h39] = {AND, ABY};
        decoder[8'h3a] = {DEC, ACC};
        decoder[8'h3c] = {BIT, ABX};
        decoder[8'h3d] = {AND, ABX};
        decoder[8'h3e] = {ROL, ABX};
        decoder[8'h3f] = {BBR, ZP};
        decoder[8'h40] = {RTI, IMP};
        decoder[8'h41] = {EOR, IZX};
        decoder[8'h42] = {NOP, IMM};
        decoder[8'h44] = {NOP, ZP};
        decoder[8'h45] = {EOR, ZP};
        decoder[8'h46] = {LSR, ZP};
        decoder[8'h47] = {RMB, ZP};
        decoder[8'h48] = {PHA, IMP};
        decoder[8'h49] = {EOR, IMM};
        decoder[8'h4a] = {LSR, ACC};
        decoder[8'h4c] = {JMP, ABS};
        decoder[8'h4d] = {EOR, ABS};
        decoder[8'h4e] = {LSR, ABS};
        decoder[8'h4f] = {BBR, ZP};
        decoder[8'h50] = {BRANCH, REL};
        decoder[8'h51] = {EOR, IZY};
        decoder[8'h52] = {EOR, IZP};
        decoder[8'h54] = {NOP, ZPX};
        decoder[8'h55] = {EOR, ZPX};
        decoder[8'h56] = {LSR, ZPX};
        decoder[8'h57] = {RMB, ZP};
        decoder[8'h58] = {CLI, IMP};
        decoder[8'h59] = {EOR, ABY};
        decoder[8'h5a] = {PHY, IMP};
        decoder[8'h5c] = {NOP, ABS};
        decoder[8'h5d] = {EOR, ABX};
        decoder[8'h5e] = {LSR, ABX};
        decoder[8'h5f] = {BBR, ZP};
        decoder[8'h60] = {RTS, IMP};
        decoder[8'h61] = {ADC, IZX};
        decoder[8'h62] = {NOP, IMM};
        decoder[8'h64] = {STZ, ZP};
        decoder[8'h65] = {ADC, ZP};
        decoder[8'h66] = {ROR, ZP};
        decoder[8'h67] = {RMB, ZP};
        decoder[8'h68] = {PLA, IMP};
        decoder[8'h69] = {ADC, IMM};
        decoder[8'h6a] = {ROR, ACC};
        decoder[8'h6c] = {JMPI, ABS};
        decoder[8'h6d] = {ADC, ABS};
        decoder[8'h6e] = {ROR, ABS};
        decoder[8'h6f] = {BBR, ZP};
        decoder[8'h70] = {BRANCH, REL};
        decoder[8'h71] = {ADC, IZY};
        decoder[8'h72] = {ADC, IZP};
        decoder[8'h74] = {STZ, ZPX};
        decoder[8'h75] = {ADC, ZPX};
        decoder[8'h76] = {ROR, ZPX};
        decoder[8'h77] = {RMB, ZP};
        decoder[8'h78] = {SEI, IMP};
        decoder[8'h79] = {ADC, ABY};
        decoder[8'h7a] = {PLY, IMP};
        decoder[8'h7c] = {JMPIX, ABX};
        decoder[8'h7d] = {ADC, ABX};
        decoder[8'h7e] = {ROR, ABX};
        decoder[8'h7f] = {BBR, ZP};
        decoder[8'h80] = {BRANCH, REL};
        decoder[8'h81] = {STA, IZX};
        decoder[8'h82] = {NOP, IMM};
        decoder[8'h84] = {STY, ZP};
        decoder[8'h85] = {STA, ZP};
        decoder[8'h86] = {STX, ZP};
        decoder[8'h87] = {SMB, ZP};
        decoder[8'h88] = {DEY, IMP};
        decoder[8'h89] = {BIT, IMM};
        decoder[8'h8a] = {TXA, IMP};
        decoder[8'h8c] = {STY, ABS};
        decoder[8'h8d] = {STA, ABS};
        decoder[8'h8e] = {STX, ABS};
        decoder[8'h8f] = {BBS, ZP};
        decoder[8'h90] = {BRANCH, REL};
        decoder[8'h91] = {STA, IZY};
        decoder[8'h92] = {STA, IZP};
        decoder[8'h94] = {STY, ZPX};
        decoder[8'h95] = {STA, ZPX};
        decoder[8'h96] = {STX, ZPY};
        decoder[8'h97] = {SMB, ZP};
        decoder[8'h98] = {TYA, IMP};
        decoder[8'h99] = {STA, ABY};
        decoder[8'h9a] = {TXS, IMP};
        decoder[8'h9c] = {STZ, ABS};
        decoder[8'h9d] = {STA, ABX};
        decoder[8'h9e] = {STZ, ABX};
        decoder[8'h9f] = {BBS, ZP};
        decoder[8'ha0] = {LDY, IMM};
        decoder[8'ha1] = {LDA, IZX};
        decoder[8'ha2] = {LDX, IMM};
        decoder[8'ha4] = {LDY, ZP};
        decoder[8'ha5] = {LDA, ZP};
        decoder[8'ha6] = {LDX, ZP};
        decoder[8'ha7] = {SMB, ZP};
        decoder[8'ha8] = {TAY, IMP};
        decoder[8'ha9] = {LDA, IMM};
        decoder[8'haa] = {TAX, IMP};
        decoder[8'hac] = {LDY, ABS};
        decoder[8'had] = {LDA, ABS};
        decoder[8'hae] = {LDX, ABS};
        decoder[8'haf] = {BBS, ZP};
        decoder[8'hb0] = {BRANCH, REL};
        decoder[8'hb1] = {LDA, IZY};
        decoder[8'hb2] = {LDA, IZP};
        decoder[8'hb4] = {LDY, ZPX};
        decoder[8'hb5] = {LDA, ZPX};
        decoder[8'hb6] = {LDX, ZPY};
        decoder[8'hb7] = {SMB, ZP};
        decoder[8'hb8] = {CLV, IMP};
        decoder[8'hb9] = {LDA, ABY};
        decoder[8'hba] = {TSX, IMP};
        decoder[8'hbc] = {LDY, ABX};
        decoder[8'hbd] = {LDA, ABX};
        decoder[8'hbe] = {LDX, ABY};
        decoder[8'hbf] = {BBS, ZP};
        decoder[8'hc0] = {CPY, IMM};
        decoder[8'hc1] = {CMP, IZX};
        decoder[8'hc2] = {NOP, IMM};
        decoder[8'hc4] = {CPY, ZP};
        decoder[8'hc5] = {CMP, ZP};
        decoder[8'hc6] = {DEC, ZP};
        decoder[8'hc7] = {SMB, ZP};
        decoder[8'hc8] = {INY, IMP};
        decoder[8'hc9] = {CMP, IMM};
        decoder[8'hca] = {DEX, IMP};
        decoder[8'hcb] = {WAI, IMP};
        decoder[8'hcc] = {CPY, ABS};
        decoder[8'hcd] = {CMP, ABS};
        decoder[8'hce] = {DEC, ABS};
        decoder[8'hcf] = {BBS, ZP};
        decoder[8'hd0] = {BRANCH, REL};
        decoder[8'hd1] = {CMP, IZY};
        decoder[8'hd2] = {CMP, IZP};
        decoder[8'hd4] = {NOP, ZPX};
        decoder[8'hd5] = {CMP, ZPX};
        decoder[8'hd6] = {DEC, ZPX};
        decoder[8'hd7] = {SMB, ZP};
        decoder[8'hd8] = {CLD, IMP};
        decoder[8'hd9] = {CMP, ABY};
        decoder[8'hda] = {PHX, IMP};
        decoder[8'hdb] = {STP, IMP};
        decoder[8'hdc] = {NOP, ABS};
        decoder[8'hdd] = {CMP, ABX};
        decoder[8'hde] = {DEC, ABX};
        decoder[8'hdf] = {BBS, ZP};
        decoder[8'he0] = {CPX, IMM};
        decoder[8'he1] = {SBC, IZX};
        decoder[8'he2] = {NOP, IMM};
        decoder[8'he4] = {CPX, ZP};
        decoder[8'he5] = {SBC, ZP};
        decoder[8'he6] = {INC, ZP};
        decoder[8'he7] = {SMB, ZP};
        decoder[8'he8] = {INX, IMP};
        decoder[8'he9] = {SBC, IMM};
        decoder[8'hec] = {CPX, ABS};
        decoder[8'hed] = {SBC, ABS};
        decoder[8'hee] = {INC, ABS};
        decoder[8'hef] = {BBS, ZP};
        decoder[8'hf0] = {BRANCH, REL};
        decoder[8'hf1] = {SBC, IZY};
        decoder[8'hf2] = {SBC, IZP};
        decoder[8'hf4] = {NOP, ZPX};
        decoder[8'hf5] = {SBC, ZPX};
        decoder[8'hf6] = {INC, ZPX};
        decoder[8'hf7] = {SMB, ZP};
        decoder[8'hf8] = {SED, IMP};
        decoder[8'hf9] = {SBC, ABY};
        decoder[8'hfa] = {PLX, IMP};
        decoder[8'hfc] = {NOP, ABS};
        decoder[8'hfd] = {SBC, ABX};
        decoder[8'hfe] = {INC, ABX};
        decoder[8'hff] = {BBS, ZP};
    end

    wire [10:0] decoded = decoder[din];
    op_t   d_op;
    mode_t d_mode;
    assign d_op = op_t'(decoded[10:4]);
    assign d_mode = mode_t'(decoded[3:0]);

    // ------------------------------------------------------------ arithmetic
    wire stores = op == STA || op == STX || op == STY || op == STZ;
    wire modifies = op == ASL || op == LSR || op == ROL || op == ROR || op == INC ||
                    op == DEC || op == TSB || op == TRB || op == RMB || op == SMB;

    // The operand of a reading instruction, or what a modifying one changes.
    wire [7:0] operand = (state == S_EXEC) ? a : din;
    wire [7:0] one_bit = 8'd1 << bit_index;

    logic [7:0] modified;
    logic       modified_c;
    always_comb begin
        modified_c = fc;
        case (op)
            ASL: {modified_c, modified} = {operand, 1'b0};
            LSR: {modified, modified_c} = {1'b0, operand};
            ROL: {modified_c, modified} = {operand, fc};
            ROR: {modified, modified_c} = {fc, operand};
            INC: modified = operand + 8'd1;
            DEC: modified = operand - 8'd1;
            TSB: modified = operand | a;
            TRB: modified = operand & ~a;
            RMB: modified = operand & ~one_bit;
            SMB: modified = operand | one_bit;
            default: modified = operand;
        endcase
    end

    // Addition and subtraction, binary and decimal, as the 65C02 does them.
    wire [8:0] add_bin = {1'b0, a} + {1'b0, din} + {8'd0, fc};
    wire [4:0] add_low = {1'b0, a[3:0]} + {1'b0, din[3:0]} + {4'd0, fc};
    wire [4:0] add_low_adj = (add_low >= 5'd10) ? {1'b1, add_low[3:0] + 4'd6} : add_low;
    wire [9:0] add_mid = {2'b0, a[7:4], 4'd0} + {2'b0, din[7:4], 4'd0} + {5'd0, add_low_adj};
    wire [9:0] add_dec = (add_mid >= 10'h0a0) ? add_mid + 10'h060 : add_mid;
    wire       add_v = fd ? (~(a[7] ^ din[7]) & (a[7] ^ add_mid[7]))
                          : (~(a[7] ^ din[7]) & (a[7] ^ add_bin[7]));
    wire [7:0] add_result = fd ? add_dec[7:0] : add_bin[7:0];
    wire       add_c = fd ? (add_dec >= 10'h100) : add_bin[8];

    wire [8:0] sub_bin = {1'b0, a} - {1'b0, din} - {8'd0, ~fc};
    wire [4:0] sub_low = {1'b0, a[3:0]} - {1'b0, din[3:0]} - {4'd0, ~fc};
    wire [7:0] sub_high = sub_bin[8] ? sub_bin[7:0] - 8'h60 : sub_bin[7:0];
    wire [7:0] sub_dec = sub_low[4] ? sub_high - 8'h06 : sub_high;
    wire       sub_v = (a[7] ^ din[7]) & (a[7] ^ sub_bin[7]);
    wire [7:0] sub_result = fd ? sub_dec : sub_bin[7:0];

    wire [7:0] compare_with = (op == CPX) ? x : (op == CPY) ? y : a;
    wire [8:0] difference = {1'b0, compare_with} - {1'b0, din};

    // ------------------------------------------------------------ branches
    logic condition;
    always_comb begin
        case (bit_index)      // bits 7:5 of a branch opcode
            3'd0: condition = !fn;
            3'd1: condition = fn;
            3'd2: condition = !fv;
            3'd3: condition = fv;
            3'd4: condition = !fc;
            3'd5: condition = fc;
            3'd6: condition = !fz;
            default: condition = fz;
        endcase
        if (always_taken) condition = 1'b1;
    end
    wire [15:0] offset = {{8{din[7]}}, din};
    wire [15:0] next_pc = pc + 16'd1;
    wire [7:0]  index = (mode == ABX) ? x : (mode == ABY) ? y : 8'd0;
    wire [15:0] absolute = {din, lo} + {8'd0, index};
    wire        interrupt = nmi_pending || (irq && !fi);

    // ------------------------------------------------------------ the bus
    always_comb begin
        addr = pc;
        dout = 8'h00;
        write = 1'b0;
        read = 1'b0;
        fetch = state == S_FETCH && !interrupt;
        case (state)
            S_PTR_LO, S_PTR_HI: addr = {8'h00, ptr};
            S_ACCESS: begin
                addr = ea;
                if (stores) begin
                    write = 1'b1;
                    dout = (op == STA) ? a : (op == STX) ? x : (op == STY) ? y : 8'h00;
                end else begin
                    read = 1'b1;
                end
            end
            S_WRITE: begin addr = ea; write = 1'b1; dout = tmp; end
            S_PUSH: begin
                addr = {8'h01, s};
                write = 1'b1;
                dout = (op == PHA) ? a : (op == PHX) ? x : (op == PHY) ? y : (status | 8'h10);
            end
            S_JSR_H, S_INT_H: begin addr = {8'h01, s}; write = 1'b1; dout = pc[15:8]; end
            S_JSR_L, S_INT_L: begin addr = {8'h01, s}; write = 1'b1; dout = pc[7:0]; end
            S_INT_P: begin addr = {8'h01, s}; write = 1'b1; dout = status; end
            S_PULL, S_RTI_P, S_RET_L, S_RET_H: addr = {8'h01, s + 8'd1};
            S_JMP_LO: addr = ea;
            S_JMP_HI: addr = ea + 16'd1;
            S_VEC_L: addr = vector;
            S_VEC_H: addr = vector + 16'd1;
            default: ;
        endcase
        if (rst) begin
            write = 1'b0;
            read = 1'b0;
        end
    end

    // ------------------------------------------------------------ execution
    always_ff @(posedge clk) begin
        nmi_seen <= nmi;
        if (nmi && !nmi_seen) nmi_pending <= 1'b1;

        if (rst) begin
            state <= S_VEC_L;
            vector <= 16'hfffc;
            s <= 8'hfd;
            fi <= 1'b1;
            fd <= 1'b0;
            brk <= 1'b0;
            nmi_pending <= 1'b0;
        end else begin
            case (state)
                S_FETCH: begin
                    if (interrupt) begin
                        brk <= 1'b0;
                        vector <= nmi_pending ? 16'hfffa : 16'hfffe;
                        if (nmi_pending) nmi_pending <= 1'b0;
                        state <= S_INT_H;
                    end else begin
                        op <= d_op;
                        mode <= d_mode;
                        bit_index <= (d_mode == REL) ? din[7:5] : din[6:4];
                        always_taken <= din == 8'h80;
                        pc <= next_pc;
                        case (d_op)
                            PHA, PHX, PHY, PHP: state <= S_PUSH;
                            PLA, PLX, PLY, PLP: state <= S_PULL;
                            RTS: state <= S_RET_L;
                            RTI: state <= S_RTI_P;
                            BRK: begin
                                brk <= 1'b1;
                                vector <= 16'hfffe;
                                pc <= pc + 16'd2;      // skips the signature byte
                                state <= S_INT_H;
                            end
                            WAI: state <= S_WAIT;
                            STP: state <= S_STOP;
                            default: state <= (d_mode == IMP || d_mode == ACC) ? S_EXEC : S_OP;
                        endcase
                    end
                end

                S_EXEC: begin
                    state <= S_FETCH;
                    case (op)
                        CLC: fc <= 1'b0;
                        SEC: fc <= 1'b1;
                        CLI: fi <= 1'b0;
                        SEI: fi <= 1'b1;
                        CLD: fd <= 1'b0;
                        SED: fd <= 1'b1;
                        CLV: fv <= 1'b0;
                        TAX: begin x <= a; fn <= a[7]; fz <= a == 0; end
                        TXA: begin a <= x; fn <= x[7]; fz <= x == 0; end
                        TAY: begin y <= a; fn <= a[7]; fz <= a == 0; end
                        TYA: begin a <= y; fn <= y[7]; fz <= y == 0; end
                        TSX: begin x <= s; fn <= s[7]; fz <= s == 0; end
                        TXS: s <= x;
                        INX: begin x <= x + 8'd1; fn <= (x + 8'd1) >> 7; fz <= x == 8'hff; end
                        DEX: begin x <= x - 8'd1; fn <= (x - 8'd1) >> 7; fz <= x == 8'h01; end
                        INY: begin y <= y + 8'd1; fn <= (y + 8'd1) >> 7; fz <= y == 8'hff; end
                        DEY: begin y <= y - 8'd1; fn <= (y - 8'd1) >> 7; fz <= y == 8'h01; end
                        ASL, LSR, ROL, ROR, INC, DEC: begin
                            a <= modified; fc <= modified_c;
                            fn <= modified[7]; fz <= modified == 0;
                        end
                        default: ;
                    endcase
                end

                S_OP: begin
                    pc <= next_pc;
                    state <= S_FETCH;
                    case (mode)
                        IMM: ;                          // executed below
                        REL: if (condition) pc <= next_pc + offset;
                        ZP:  begin ea <= {8'h00, din};     state <= S_ACCESS; end
                        ZPX: begin ea <= {8'h00, din + x}; state <= S_ACCESS; end
                        ZPY: begin ea <= {8'h00, din + y}; state <= S_ACCESS; end
                        IZX: begin ptr <= din + x; state <= S_PTR_LO; end
                        IZY, IZP: begin ptr <= din; state <= S_PTR_LO; end
                        default: begin
                            // JSR pushes the address of the high byte and reads it last.
                            lo <= din;
                            state <= (op == JSR) ? S_JSR_H : S_HI;
                        end
                    endcase
                end

                S_HI: begin
                    pc <= next_pc;
                    ea <= absolute;
                    if (op == JMP) begin
                        pc <= absolute;
                        state <= S_FETCH;
                    end else if (op == JMPI || op == JMPIX) begin
                        state <= S_JMP_LO;
                    end else begin
                        state <= S_ACCESS;
                    end
                end

                S_PTR_LO: begin lo <= din; ptr <= ptr + 8'd1; state <= S_PTR_HI; end
                S_PTR_HI: begin
                    ea <= {din, lo} + {8'd0, (mode == IZY) ? y : 8'd0};
                    state <= S_ACCESS;
                end

                S_ACCESS: begin
                    state <= S_FETCH;
                    if (op == BBR || op == BBS) begin
                        tmp <= din;
                        state <= S_BB;
                    end else if (modifies) begin
                        tmp <= modified;
                        state <= S_WRITE;
                        if (op == TSB || op == TRB) begin
                            fz <= (din & a) == 0;
                        end else if (op != RMB && op != SMB) begin
                            fc <= modified_c;
                            fn <= modified[7];
                            fz <= modified == 0;
                        end
                    end
                end

                S_WRITE: state <= S_FETCH;

                S_BB: begin
                    pc <= ((tmp[bit_index]) == (op == BBS)) ? next_pc + offset : next_pc;
                    state <= S_FETCH;
                end

                S_PUSH: begin s <= s - 8'd1; state <= S_FETCH; end
                S_PULL: begin
                    s <= s + 8'd1;
                    state <= S_FETCH;
                    if (op == PLP) begin
                        fn <= din[7]; fv <= din[6]; fd <= din[3]; fi <= din[2];
                        fz <= din[1]; fc <= din[0];
                    end else begin
                        if (op == PLA) a <= din;
                        if (op == PLX) x <= din;
                        if (op == PLY) y <= din;
                        fn <= din[7];
                        fz <= din == 0;
                    end
                end

                S_JSR_H: begin s <= s - 8'd1; state <= S_JSR_L; end
                S_JSR_L: begin s <= s - 8'd1; state <= S_JSR_T; end
                S_JSR_T: begin pc <= {din, lo}; state <= S_FETCH; end

                S_RTI_P: begin
                    s <= s + 8'd1;
                    fn <= din[7]; fv <= din[6]; fd <= din[3]; fi <= din[2];
                    fz <= din[1]; fc <= din[0];
                    state <= S_RET_L;
                end
                S_RET_L: begin lo <= din; s <= s + 8'd1; state <= S_RET_H; end
                S_RET_H: begin
                    // JSR pushed the address of its last byte.
                    pc <= {din, lo} + {15'd0, op == RTS};
                    s <= s + 8'd1;
                    state <= S_FETCH;
                end

                S_JMP_LO: begin lo <= din; state <= S_JMP_HI; end
                S_JMP_HI: begin pc <= {din, lo}; state <= S_FETCH; end

                S_INT_H: begin s <= s - 8'd1; state <= S_INT_L; end
                S_INT_L: begin s <= s - 8'd1; state <= S_INT_P; end
                S_INT_P: begin
                    s <= s - 8'd1;
                    fi <= 1'b1;
                    fd <= 1'b0;
                    state <= S_VEC_L;
                end
                S_VEC_L: begin lo <= din; state <= S_VEC_H; end
                S_VEC_H: begin pc <= {din, lo}; brk <= 1'b0; state <= S_FETCH; end

                // Any interrupt ends the wait, also a masked one.
                S_WAIT: if (irq || nmi_pending) state <= S_FETCH;
                default: ;     // S_STOP: until reset
            endcase

            // Instructions that read their operand, immediately or from memory.
            if ((state == S_OP && mode == IMM) || (state == S_ACCESS && !stores)) begin
                case (op)
                    ORA: begin a <= a | din; fn <= a[7] | din[7]; fz <= (a | din) == 0; end
                    AND: begin a <= a & din; fn <= a[7] & din[7]; fz <= (a & din) == 0; end
                    EOR: begin a <= a ^ din; fn <= a[7] ^ din[7]; fz <= (a ^ din) == 0; end
                    ADC: begin
                        a <= add_result; fc <= add_c; fv <= add_v;
                        fn <= add_result[7]; fz <= add_result == 0;
                    end
                    SBC: begin
                        a <= sub_result; fc <= !sub_bin[8]; fv <= sub_v;
                        fn <= sub_result[7]; fz <= sub_result == 0;
                    end
                    CMP, CPX, CPY: begin
                        fc <= !difference[8]; fn <= difference[7]; fz <= difference[7:0] == 0;
                    end
                    BIT: begin
                        fz <= (a & din) == 0;
                        if (mode != IMM) begin fn <= din[7]; fv <= din[6]; end
                    end
                    LDA: begin a <= din; fn <= din[7]; fz <= din == 0; end
                    LDX: begin x <= din; fn <= din[7]; fz <= din == 0; end
                    LDY: begin y <= din; fn <= din[7]; fz <= din == 0; end
                    default: ;
                endcase
            end
        end
    end
endmodule
