// tb_link_equiv.v: with the wireless link off (net_ctl = 0) the GB/GBC core's
// link.v must behave exactly like the shared one it replaces
// (fpga/esp32t/src/rtl/EMU/CORE/link.v, renamed link_orig by run.sh). Both
// get the same random CPU writes to SB / SC and the same random external
// clock and data on the physical port; every output is compared every cycle.
// Run: fpga/cores/gb-gbc/tests/link/run.sh
`timescale 1ns/1ps

module tb_link_equiv;
    reg clk = 0;
    always #29.8 clk = ~clk;
    reg rst = 1;
    reg [1:0] ce_div = 0;
    always @(posedge clk) ce_div <= ce_div + 1;
    wire ce = (ce_div == 2'd3);

    reg sel_sc = 0, sel_sb = 0, cpu_wr_n = 1;
    reg [7:0] cpu_do = 0;
    reg ext_clk = 1, ext_data = 1;

    wire [7:0] sb_a, sb_b, sc_a, sc_b;
    wire irq_a, irq_b, st_a, st_b, ic_a, ic_b, co_a, co_b, do_a, do_b;
    wire [14:0] sts;
    wire stop;

    link dut (
        .clk_sys(clk), .ce(ce), .rst(rst),
        .sel_sc(sel_sc), .sel_sb(sel_sb), .cpu_wr_n(cpu_wr_n),
        .sc_start_in(cpu_do[7]), .sc_speed_in(cpu_do[1]), .sc_int_clock_in(cpu_do[0]),
        .sb_in(cpu_do), .sc_r(sc_a),
        .serial_clk_in(ext_clk), .serial_data_in(ext_data),
        .serial_clk_out(co_a), .serial_data_out(do_a),
        .sb(sb_a), .serial_irq(irq_a), .sc_start(st_a), .sc_int_clock(ic_a),
        .net_ctl(23'd0), .net_sts(sts), .net_double_speed(1'b0), .net_cpu_stop(stop),
        .SaveStateBus_Din(64'd0), .SaveStateBus_Adr(10'd0), .SaveStateBus_wren(1'b0),
        .SaveStateBus_rst(1'b0), .SaveStateBus_Dout()
    );
    link_orig original (
        .clk_sys(clk), .ce(ce), .rst(rst),
        .sel_sc(sel_sc), .sel_sb(sel_sb), .cpu_wr_n(cpu_wr_n),
        .sc_start_in(cpu_do[7]), .sc_speed_in(cpu_do[1]), .sc_int_clock_in(cpu_do[0]),
        .sb_in(cpu_do), .sc_r(sc_b),
        .serial_clk_in(ext_clk), .serial_data_in(ext_data),
        .serial_clk_out(co_b), .serial_data_out(do_b),
        .sb(sb_b), .serial_irq(irq_b), .sc_start(st_b), .sc_int_clock(ic_b),
        .SaveStateBus_Din(64'd0), .SaveStateBus_Adr(10'd0), .SaveStateBus_wren(1'b0),
        .SaveStateBus_rst(1'b0), .SaveStateBus_Dout()
    );

    integer errors = 0, cycles = 0, irqs = 0, writes = 0;
    always @(posedge clk) if (!rst) begin
        cycles = cycles + 1;
        if (irq_a && ce) irqs = irqs + 1;
        if ({sb_a, sc_a, irq_a, st_a, ic_a, co_a, do_a} !== {sb_b, sc_b, irq_b, st_b, ic_b, co_b, do_b}) begin
            errors = errors + 1;
            if (errors < 10) $display("FAIL at %0d: new sb=%02h sc=%02h irq=%b clk=%b data=%b, old sb=%02h sc=%02h irq=%b clk=%b data=%b",
                cycles, sb_a, sc_a, irq_a, co_a, do_a, sb_b, sc_b, irq_b, co_b, do_b);
        end
        if (sts !== 15'd0 || stop !== 1'b0) begin
            errors = errors + 1;
            if (errors < 10) $display("FAIL at %0d: network outputs active with the link off", cycles);
        end
    end

    // A partner clocking the port as master: toggles every ~8 us on average.
    integer seed = 32'h1A2B3C4D;
    always @(posedge clk) begin
        if (($random(seed) & 127) == 0) ext_clk <= ~ext_clk;
        if (($random(seed) & 255) == 0) ext_data <= ~ext_data;
    end

    integer i, r;
    initial begin
        repeat (10) @(posedge clk);
        rst = 0;
        for (i = 0; i < 2000; i = i + 1) begin
            repeat (($random(seed) & 16383) + 1) @(posedge clk);
            r = $random(seed);
            @(posedge clk); #1;
            sel_sc <= r[8]; sel_sb <= !r[8]; cpu_wr_n <= 0;
            // SC values a game uses, or a random SB byte
            cpu_do <= r[8] ? {r[9] | r[13], 5'd0, r[10] & r[11], r[12]} : r[7:0];
            repeat (4) @(posedge clk);
            sel_sc <= 0; sel_sb <= 0; cpu_wr_n <= 1;
            writes = writes + 1;
        end
        repeat (40000) @(posedge clk);
        $display("%0d cycles, %0d CPU writes, %0d serial IRQs compared", cycles, writes, irqs);
        if (errors == 0 && irqs > 300) $display("ALL PASSED");
        else $display("%0d FAILED (irqs %0d)", errors, irqs);
        $finish;
    end
endmodule
