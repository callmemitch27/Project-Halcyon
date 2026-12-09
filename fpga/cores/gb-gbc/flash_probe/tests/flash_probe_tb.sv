// Icarus Verilog test for flash_probe.sv against a small SPI NOR model.
// Run: fpga/cores/gb-gbc/flash_probe/tests/run.sh
`timescale 1ns/1ps
module spi_nor_model (
    input cs_n, input sck, input mosi, output reg miso = 1'bz,
    input wp_n, input hold_n
);
    // Bit-counting model: bits 0-7 are the opcode, then 24 address bits for
    // 0x03; after that the part drives one reply bit per falling edge.
    reg [7:0] memory [0:255];          // 0x100000..0x1000FF
    reg [31:0] shift; reg [7:0] opcode; reg [23:0] address;
    integer bitpos = 0, commands = 0, bad = 0;
    initial begin : fill
        integer i; for (i = 0; i < 256; i = i + 1) memory[i] = 8'hA0 ^ i[7:0];
    end
    function [7:0] reply(input integer n);
        case (opcode)
            8'h9F: reply = n == 0 ? 8'hEF : n == 1 ? 8'h40 : 8'h16;   // W25Q32-style ID
            8'h05: reply = 8'h00;
            8'h35: reply = 8'h02;                                     // QE set
            8'h15: reply = 8'h60;
            8'h03: reply = memory[(address + n) & 24'hFF];
            default: reply = 8'hFF;
        endcase
    endfunction
    wire integer command_bits = opcode == 8'h03 ? 32 : 8;
    always @(negedge cs_n) begin
        bitpos = 0; miso = 1'bz;
        if (!wp_n || !hold_n) begin $display("FAIL: WP#/HOLD# low"); bad = bad + 1; end
    end
    always @(posedge cs_n) miso = 1'bz;
    always @(posedge sck) if (!cs_n) begin
        shift = {shift[30:0], mosi}; bitpos = bitpos + 1;
        if (bitpos == 8) begin
            opcode = shift[7:0]; commands = commands + 1;
            if (opcode != 8'h9F && opcode != 8'h05 && opcode != 8'h35 && opcode != 8'h15 && opcode != 8'h03) begin
                $display("FAIL: forbidden opcode %02x", opcode); bad = bad + 1;
            end
        end
        if (bitpos == 32 && opcode == 8'h03) address = shift[23:0];
    end
    always @(negedge sck) if (!cs_n && bitpos >= 8 && bitpos >= command_bits) begin : drive
        integer k; reg [7:0] b;
        k = bitpos - command_bits; b = reply(k / 8); miso = b[7 - (k % 8)];
    end
endmodule

module flash_probe_tb;
    reg clk = 0, reset = 1, start = 0; reg [23:0] address = 24'h100004;
    wire busy, done; wire [23:0] jedec; wire [7:0] sr1, sr2, sr3; wire [31:0] data;
    wire cs_n, sck, mosi, miso, wp_n, hold_n;
    always #59.6 clk = ~clk;   // about 8.4 MHz, like gClk
    flash_probe dut(.clk(clk), .reset(reset), .start(start), .address(address), .busy(busy), .done(done),
        .jedec(jedec), .sr1(sr1), .sr2(sr2), .sr3(sr3), .data(data),
        .flash_cs_n(cs_n), .flash_sck(sck), .flash_mosi(mosi), .flash_miso(miso),
        .flash_wp_n(wp_n), .flash_hold_n(hold_n));
    spi_nor_model flash(.cs_n(cs_n), .sck(sck), .mosi(mosi), .miso(miso), .wp_n(wp_n), .hold_n(hold_n));
    integer failures = 0;
    task check(input [63:0] got, input [63:0] want, input [8*8-1:0] name);
        if (got !== want) begin $display("FAIL: %0s = %h, want %h", name, got, want); failures = failures + 1; end
    endtask
    initial begin
        if (!cs_n) begin $display("FAIL: CS# low at power-up"); failures = failures + 1; end
        repeat (4) @(posedge clk); reset = 0;
        repeat (4) @(posedge clk);
        if (!cs_n || sck) begin $display("FAIL: bus not idle"); failures = failures + 1; end
        @(posedge clk) start = 1; @(posedge clk) start = 0;
        wait (done); @(posedge clk);
        check(jedec, 24'hEF4016, "jedec"); check(sr1, 8'h00, "sr1"); check(sr2, 8'h02, "sr2");
        check(sr3, 8'h60, "sr3");
        check(data, {8'hA0^8'h04, 8'hA0^8'h05, 8'hA0^8'h06, 8'hA0^8'h07}, "data");
        check(flash.commands, 5, "commands"); check(busy, 0, "busy"); check(cs_n, 1, "cs_n");
        // A second run at another address reuses the bus cleanly.
        address = 24'h1000F0; @(posedge clk) start = 1; @(posedge clk) start = 0;
        wait (done); @(posedge clk);
        check(data, {8'hA0^8'hF0, 8'hA0^8'hF1, 8'hA0^8'hF2, 8'hA0^8'hF3}, "data2");
        check(flash.commands, 10, "commands2");
        failures = failures + flash.bad;
        if (failures == 0) $display("PASS flash_probe: jedec=%h sr=%h/%h/%h data=%h", jedec, sr1, sr2, sr3, data);
        $finish;
    end
    initial begin #20000000 $display("FAIL: timeout"); $finish; end
endmodule
