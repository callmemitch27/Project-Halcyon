`timescale 1ns/1ps
// Checks the backlight PWM cut from system_monitor.sv, driven like top.v's
// secondCounter (23 bits, gClk): one pulse per 8192 ticks, on-time 24, 72,
// 224 and 680 ticks for brightness 0..3 and ModRetro's 1.3.0 duty
// (512*brightness+32 ticks, 16*brightness+1 of 256) for 4..15, each level
// brighter, and off when appear_off, before LCD init or before the backlight
// init.
module tb;
    reg clk = 0;
    always #59.6 clk = ~clk;   // gClk 8.388608 MHz
    reg [3:0] brightness = 0;
    reg appear_off = 0, init_done = 1, bl_init = 1;
    reg [22:0] secondCounter = 0;
    always @(posedge clk) secondCounter <= (secondCounter == 8388607) ? 23'd0 : secondCounter + 1'd1;
    wire pwm;
    halcyon_bl_stage dut(.clk(clk), .bl_count(secondCounter[12:0]), .brightness(brightness), .appear_off(appear_off),
                         .LCD_INIT_DONE(init_done), .LCD_BACKLIGHT_INIT(bl_init), .LCD_PWM(pwm));

    integer errors = 0, checks = 0;
    integer L, i, on, rises, prev_on, want;
    reg last;
    task measure(output integer on_ticks, output integer rise_count);
        integer t; reg p;
        begin
            // Start at the end of a period (count 8191, always off) so the
            // window is exactly one period.
            @(posedge clk); while (secondCounter[12:0] != 13'd8191) @(posedge clk);
            #1; on_ticks = 0; rise_count = 0; p = pwm;
            for (t = 0; t < 8192; t = t + 1) begin
                @(posedge clk); #1;
                if (pwm) on_ticks = on_ticks + 1;
                if (pwm && !p) rise_count = rise_count + 1;
                p = pwm;
            end
        end
    endtask
    initial begin
        prev_on = 0;
        for (L = 0; L < 16; L = L + 1) begin
            brightness = L;
            repeat (8192) @(posedge clk);
            measure(on, rises);
            case (L)
                0: want = 24;
                1: want = 72;
                2: want = 224;
                3: want = 680;
                default: want = 512 * L + 32;
            endcase
            checks = checks + 3;
            if (on != want) begin errors = errors + 1; $display("FAIL level %0d: on %0d ticks, want %0d", L + 1, on, want); end
            if (rises != 1) begin errors = errors + 1; $display("FAIL level %0d: %0d pulses per 8192 ticks", L + 1, rises); end
            if (on <= prev_on) begin errors = errors + 1; $display("FAIL level %0d: not brighter than level %0d", L + 1, L); end
            $display("level %2d: %4d/8192 ticks = %6.3f%%, %7.2f us at 1.024 kHz", L + 1, on, 100.0 * on / 8192, on / 8.388608);
            prev_on = on;
        end
        appear_off = 1; measure(on, rises); checks = checks + 1;
        if (on != 0) begin errors = errors + 1; $display("FAIL appear_off: on %0d", on); end
        appear_off = 0; init_done = 0; measure(on, rises); checks = checks + 1;
        if (on != 0) begin errors = errors + 1; $display("FAIL LCD init: on %0d", on); end
        init_done = 1; bl_init = 0; measure(on, rises); checks = checks + 1;
        if (on != 0) begin errors = errors + 1; $display("FAIL backlight init: on %0d", on); end
        if (errors == 0) $display("PASS: %0d checks", checks);
        else $display("FAILED: %0d of %0d checks", errors, checks);
        $finish;
    end
endmodule
