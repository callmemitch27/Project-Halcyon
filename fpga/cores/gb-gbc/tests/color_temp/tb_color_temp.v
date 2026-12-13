// tb_color_temp.v: the GB/GBC core's color temperature stage (vid_system_top.v,
// enable as wired in top.v; run.sh cuts both out of the real files).
//
// Reference: the warm stage of Shiny Relay FPGA 18.33 (GPL-3.0,
// github.com/twodayslate/shinyrelay, esp32t/src/rtl/EMU/CORE/video.v, "warm
// whites"), copied below as sr1833_stage. Halcyon's stage was already the same
// math (both come from ModRetro's stock video.v); 18.33 applies it to every
// pixel instead of only in GBC mode. The checks follow Shiny Relay's
// esp32t/sim_cwl/tb_warm.v:
//   every pixel x level 0..7 x gbc_mode 0/1 equals the 18.33 stage (so a Game
//   Boy game is warmed exactly as a Game Boy Color game);
//   level 0 (NEUTRAL) leaves every pixel as it was;
//   a pixel with fewer than two bright channels (bit 4) never moves;
//   red never falls, blue never rises, and both move monotonically with level.
//
// Night style (Halcyon, colorTempNight = 1): levels 1 to 7 scale green and blue
// by 8-bit gains towards blackbody white points (5500K to 2700K), red kept:
// out = (in * gain + 128) >> 8. Checks: equals that model; level 0 leaves every
// pixel as it was; black stays black; green and blue never rise and fall
// monotonically with level; red never moves.
`timescale 1ns/1ps
module sr1833_stage(input [14:0] lcd_rgb_raw, input [2:0] gbc_color_temp, output [14:0] lcd_rgb_temp);
    function [4:0] sat_add5;
        input [4:0] val;
        input [2:0] delta;
        reg [5:0] sum;
        begin
            sum = {1'b0, val} + {3'b0, delta};
            sat_add5 = sum[5] ? 5'd31 : sum[4:0];
        end
    endfunction
    function [4:0] sat_sub5;
        input [4:0] val;
        input [2:0] delta;
        begin
            sat_sub5 = (val < {2'b0, delta}) ? 5'd0 : (val - {2'b0, delta});
        end
    endfunction
    wire [4:0] rgb_r = lcd_rgb_raw[4:0];
    wire [4:0] rgb_g = lcd_rgb_raw[9:5];
    wire [4:0] rgb_b = lcd_rgb_raw[14:10];
    wire [2:0] color_temp_level = (gbc_color_temp > 3'd5) ? 3'd5 : gbc_color_temp;
    wire bright_hi  = rgb_r[4] & rgb_g[4] & rgb_b[4];
    wire bright_mid = (rgb_r[4] & rgb_g[4]) | (rgb_r[4] & rgb_b[4]) | (rgb_g[4] & rgb_b[4]);
    wire [2:0] gated_delta = bright_hi ? color_temp_level : bright_mid ? {1'b0, color_temp_level[2:1]} : 3'd0;
    wire [2:0] green_delta = {1'b0, gated_delta[2:1]};
    assign lcd_rgb_temp = {sat_sub5(rgb_b, gated_delta), sat_add5(rgb_g, green_delta), sat_add5(rgb_r, gated_delta)};
endmodule

module night_model(input [14:0] px, input [2:0] lvl, output [14:0] out);
    reg [7:0] gg, gb;
    always @* case (lvl)
        3'd1: begin gg = 236; gb = 224; end
        3'd2: begin gg = 228; gb = 206; end
        3'd3: begin gg = 219; gb = 186; end
        3'd4: begin gg = 209; gb = 163; end
        3'd5: begin gg = 196; gb = 137; end
        3'd6: begin gg = 180; gb = 107; end
        3'd7: begin gg = 169; gb = 87;  end
        default: begin gg = 0; gb = 0; end
    endcase
    wire [12:0] g = px[9:5] * gg + 13'd128;
    wire [12:0] b = px[14:10] * gb + 13'd128;
    assign out = (lvl == 0) ? px : {b[12:8], g[12:8], px[4:0]};
endmodule

module tb_color_temp;
    reg  [14:0] raw;
    reg  [2:0]  lvl;
    reg         gbc, night;
    wire [14:0] got, want_classic, want_night;
    halcyon_ct_stage dut(.px_in(raw), .colorTempLevel(lvl), .colorTempNight(night), .gbc_mode(gbc), .out_px(got));
    sr1833_stage     ref_stage(.lcd_rgb_raw(raw), .gbc_color_temp(lvl), .lcd_rgb_temp(want_classic));
    night_model      ref_night(.px(raw), .lvl(lvl), .out(want_night));
    integer p, l, g, n, cases, bad, warmed_dmg, night_moved;
    reg [14:0] prev;
    task fail(input [8*16-1:0] what);
        begin
            bad = bad + 1;
            if (bad < 10) $display("%0s night %0d gbc %0d px %h lvl %0d got %h", what, night, gbc, raw, lvl, got);
        end
    endtask
    initial begin
        cases = 0; bad = 0; warmed_dmg = 0; night_moved = 0;
        for (n = 0; n < 2; n = n + 1)
        for (g = 0; g < 2; g = g + 1)
            for (p = 0; p < 32768; p = p + 1) begin
                prev = p[14:0];
                for (l = 0; l < 8; l = l + 1) begin
                    raw = p[14:0]; lvl = l[2:0]; gbc = g[0]; night = n[0]; #1;
                    cases = cases + 1;
                    if (l == 0 && got !== raw) fail("NEUTRAL MOVED");
                    if (!night) begin
                        if (got !== want_classic) fail("CLASSIC MISMATCH");
                        if ((raw[4] + raw[9] + raw[14]) < 2 && got !== raw) fail("DARK MOVED");
                        if (got[4:0] < raw[4:0] || got[14:10] > raw[14:10]) fail("WRONG WAY");
                        if (l >= 1 && l <= 5) begin
                            if (got[4:0] < prev[4:0] || got[14:10] > prev[14:10]) fail("NOT MONOTONIC");
                            prev = got;
                        end
                        if (g == 0 && l > 0 && got !== raw) warmed_dmg = warmed_dmg + 1;
                    end else begin
                        if (got !== want_night) fail("NIGHT MISMATCH");
                        if (raw == 15'd0 && got !== 15'd0) fail("BLACK MOVED");
                        if (got[4:0] !== raw[4:0]) fail("RED MOVED");
                        if (got[9:5] > raw[9:5] || got[14:10] > raw[14:10]) fail("BRIGHTER");
                        if (got[9:5] > prev[9:5] || got[14:10] > prev[14:10]) fail("NOT MONOTONIC");
                        prev = got;
                        if (g == 0 && l > 0 && got !== raw) night_moved = night_moved + 1;
                    end
                end
            end
        // A few Game Boy shades for the log (gbc_mode 0).
        gbc = 0;
        for (n = 0; n < 2; n = n + 1)
        for (l = 0; l < 8; l = l + 1) begin
            lvl = l[2:0]; night = n[0];
            raw = 15'h7FFF;              #1; $write("%0s lvl %0d: white %h", night ? "night  " : "classic", l, got);
            raw = {5'd15, 5'd28, 5'd19}; #1; $write(" | pale green %h", got);
            raw = {5'd2, 5'd2, 5'd2};    #1; $display(" | near black %h", got);
        end
        $display("%0d cases, %0d bad; Game Boy (gbc_mode 0) pixel/level pairs changed: classic %0d, night %0d", cases, bad, warmed_dmg, night_moved);
        if (bad == 0 && warmed_dmg > 0 && night_moved > 0) $display("TB_COLOR_TEMP PASS");
        else $display("TB_COLOR_TEMP FAIL");
        $finish;
    end
endmodule
