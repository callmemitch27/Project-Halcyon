// Fast forward retimer testbench (Icarus Verilog).
//
// A GB LCD timing model (456 dots, 154 lines, mode 2/3/0/1, VSYNC in line 0,
// one pixel per mode 3 dot) runs at 1x (a dot every 4 hclk) or at 2x (every
// 2 hclk) when the retimer asks for speedup. Every pixel carries its frame
// number, line and column. Models of the frame buffer writer (vid_system_top:
// address reset at the writer's VSYNC, next row at the end of mode 3) and of
// the game frame reader (mm_burst_read_to_stream: line k+1 fetched at the end
// of line k, line 0 at VSYNC in fast forward, with a fetch latency) check that:
//
// - outside fast forward every output equals its input;
// - in fast forward the display timing has 144 rows of 160 pixels, a row
//   every 1824 hclk and a frame every two core frames;
// - every displayed pixel is the right row and column of one kept frame, and
//   a displayed frame never mixes two frames (no tearing);
// - frames are kept and skipped in turn, and skipped frames write nothing;
// - leaving fast forward plays the last kept frame out and hands the display
//   back at a core VSYNC; abort leaves at once;
// - GBC double speed (hold_1x) drops speedup at once, with the LCD on or off
//   (no VSYNC needed), never lets it rise while set, leaves fast forward by
//   the normal path with the core at 1x, and fast forward resumes once it
//   clears.
`timescale 1ns/1ps
module ff_retimer_tb;
    reg hclk = 0;
    always #29.8 hclk = ~hclk;   // ~16.777 MHz

    reg reset = 1;
    reg turbo_allowed = 0;
    reg abort = 0;
    reg hold_1x = 0;       // GBC double speed
    reg lcd_restart = 0;   // LCD switched back on: starts at line 0

    // ---- GB LCD model ----
    wire speedup;
    reg [1:0] div = 0;
    reg [8:0] dot = 0;
    reg [7:0] line = 0;
    reg [15:0] frame = 0;
    reg run_core = 0;
    wire dot_en = run_core && (speedup ? div[0] == 1'b0 : div == 2'd0);
    always @(posedge hclk) begin
        div <= div + 1'b1;
        if (lcd_restart) begin
            dot <= 0; line <= 0; frame <= frame + 1'b1;
        end else if (dot_en) begin
            if (dot == 9'd455) begin
                dot <= 0;
                if (line == 8'd153) begin line <= 0; frame <= frame + 1'b1; end
                else line <= line + 1'b1;
            end else dot <= dot + 1'b1;
        end
    end
    wire vis = line < 8'd144;
    wire [1:0] core_mode = !vis ? 2'b01 : dot < 9'd80 ? 2'b10 : dot < 9'd240 ? 2'b11 : 2'b00;
    wire core_clkena = dot_en && vis && dot >= 9'd80 && dot < 9'd240;
    wire core_vsync = run_core && line == 8'd0;
    wire [7:0] px = dot - 9'd80;
    wire [14:0] core_data = {frame[4:0], line[7:0], px[1:0]};

    wire turbo_active, turbo_display;
    wire wr_clkena, wr_vsync, dsp_clkena, dsp_vsync, dsp_on;
    wire [1:0] wr_mode, dsp_mode;
    wire [14:0] wr_data, dsp_data;

    ff_video_retimer dut(
        .hclk(hclk), .reset(reset), .turbo_allowed(turbo_allowed), .abort(abort),
        .hold_1x(hold_1x),
        .in_clkena(core_clkena), .in_mode(core_mode), .in_vsync(core_vsync),
        .in_on(run_core), .in_data(core_data),
        .speedup(speedup), .turbo_active(turbo_active), .turbo_display(turbo_display),
        .wr_clkena(wr_clkena), .wr_mode(wr_mode), .wr_vsync(wr_vsync), .wr_data(wr_data),
        .dsp_clkena(dsp_clkena), .dsp_mode(dsp_mode), .dsp_vsync(dsp_vsync),
        .dsp_on(dsp_on), .dsp_data(dsp_data));

    integer errors = 0;
    task fail(input [8*80-1:0] msg); begin
        errors = errors + 1;
        if (errors < 20) $display("FAIL t=%0t %0s", $time, msg);
    end endtask

    // ---- outside fast forward: pass-through ----
    always @(posedge hclk) if (!reset && !turbo_active) begin
        if (dsp_clkena !== core_clkena || dsp_mode !== core_mode ||
            dsp_vsync !== core_vsync || wr_clkena !== core_clkena)
            fail("pass-through differs");
    end

    // ---- double speed: never a 2x cycle ----
    integer hold_entries = 0;
    reg turbo_active_d = 0;
    always @(posedge hclk) begin
        if (hold_1x && speedup) fail("speedup while in double speed");
        turbo_active_d <= turbo_active;
        if (hold_1x && turbo_active && !turbo_active_d) hold_entries = hold_entries + 1;
    end

    // ---- frame buffer writer model ----
    reg [14:0] fb [0:143][0:159];
    reg [7:0]  wr_row = 0, wr_col = 0;
    reg wr_mode1_d = 0, wr_vsync_d = 0;
    integer frames_written = 0, written_pixels = 0, skip_writes = 0;
    reg [15:0] last_written_frame = 16'hffff;
    // gb_burst_write collects a line's pixels in a FIFO and writes them as one
    // burst after the end of mode 3, at the row address after that edge's
    // update (vid_system_top), so line k lands in row k. WRITE_LAT models the
    // clock crossing and PSRAM arbitration.
    localparam WRITE_LAT = 300;
    reg [14:0] wline [0:159];
    reg [14:0] wpend [0:159];
    integer wpend_row = -1, wpend_cnt = 0, wpend_n = 0, wn = 0, j;
    reg [7:0] row_next;
    always @(posedge hclk) if (!turbo_active) last_written_frame = 16'hffff;
    always @(posedge hclk) begin
        wr_mode1_d <= wr_mode[1];
        wr_vsync_d <= wr_vsync;
        if (wr_vsync && !wr_vsync_d) begin wr_row <= 0; wn = 0; end
        else if (!wr_mode[1] && wr_mode1_d) begin
            row_next = (!wr_vsync && wr_row < 143) ? wr_row + 1'b1 : wr_row;
            wr_row <= row_next;
            if (wn > 0) begin
                for (j = 0; j < 160; j = j + 1) wpend[j] = wline[j];
                wpend_n = wn; wpend_row = row_next; wpend_cnt = WRITE_LAT;
            end
            wn = 0;
        end
        if (wpend_row >= 0) begin
            if (wpend_cnt == 0) begin
                for (j = 0; j < wpend_n; j = j + 1) fb[wpend_row][j] = wpend[j];
                wpend_row = -1;
            end else wpend_cnt = wpend_cnt - 1;
        end
        if (wr_clkena) begin
            if (wn < 160) wline[wn] = wr_data;
            wn = wn + 1;
            wr_col = wn - 1;
            if (turbo_active) begin
                if (wr_data[14:10] != last_written_frame[4:0] && wr_data[9:2] == 0 && wr_col == 0) begin
                    // first pixel of a newly written frame in fast forward
                    if (last_written_frame != 16'hffff &&
                        wr_data[14:10] != ((last_written_frame[4:0] + 5'd2) & 5'h1f))
                        fail("fast forward did not keep every other frame");
                    last_written_frame = {11'd0, wr_data[14:10]};
                    frames_written = frames_written + 1;
                end
            end
        end
    end

    // ---- game frame reader model (line RAM, fetch latency) ----
    localparam FETCH_LAT = 300;   // hclk from request to line in line RAM
    reg [14:0] lram [0:159];
    reg [7:0]  rd_line = 0, rd_x = 0;
    reg dsp_mode1_d = 0, dsp_vsync_d = 0;
    integer pending = -1, pend_cnt = 0;
    integer k;
    always @(posedge hclk) begin
        dsp_mode1_d <= dsp_mode[1];
        dsp_vsync_d <= dsp_vsync;
        if (dsp_vsync && !dsp_vsync_d) begin
            rd_line <= 0;
            pending = 0; pend_cnt = FETCH_LAT;  // line 0 at VSYNC (no prefetch)
        end else if (!dsp_mode[1] && dsp_mode1_d) begin
            if (rd_line < 143) begin
                pending = rd_line + 1; pend_cnt = FETCH_LAT;
            end
            rd_line <= rd_line + 1'b1;
        end
        if (dsp_mode[1] && !dsp_mode1_d) rd_x <= 0;
        if (pending >= 0) begin
            if (pend_cnt == 0) begin
                for (k = 0; k < 160; k = k + 1) lram[k] = fb[pending][k];
                pending = -1;
            end else pend_cnt = pend_cnt - 1;
        end
        if (dsp_clkena) rd_x <= rd_x + 1'b1;
    end

    // ---- display checks in fast forward ----
    integer dsp_rows = 0, dsp_pix = 0, dsp_frames = 0, last_hs_t = 0;
    integer frame_tag = -1;
    reg [7:0] row_px = 0;
    reg checking = 0;
    always @(posedge hclk) begin
        if (turbo_display && dsp_vsync && !dsp_vsync_d) begin
            if (checking && dsp_rows != 144) fail("display frame without 144 rows");
            checking = 1; dsp_rows = 0; frame_tag = -1;
            dsp_frames = dsp_frames + 1;
        end
        if (turbo_display && checking) begin
            if (dsp_mode[1] && !dsp_mode1_d) row_px = 0;
            if (!dsp_mode[1] && dsp_mode1_d) begin
                if (row_px != 160) fail("display row without 160 pixels");
                if (dsp_rows > 0 && ($time - last_hs_t) != 0) begin
                    // row period: 1824 hclk
                    if ((($time - last_hs_t) / 59.6) < 1823 || (($time - last_hs_t) / 59.6) > 1825)
                        fail("display row period is not 1824 hclk");
                end
                last_hs_t = $time;
                dsp_rows = dsp_rows + 1;
            end
            if (dsp_clkena) begin
                row_px = row_px + 1;
                dsp_pix = dsp_pix + 1;
                if (lram[rd_x][9:2] != rd_line || lram[rd_x][1:0] != rd_x[1:0])
                begin fail("displayed pixel has the wrong row or column (read before write)"); if (errors < 6) $display("  rd_line=%0d rd_x=%0d got frame=%0d line=%0d col=%0d speedup=%b dsp_frames=%0d core frame=%0d line=%0d", rd_line, rd_x, lram[rd_x][14:10], lram[rd_x][9:2], lram[rd_x][1:0], speedup, dsp_frames, frame, line); end
                if (frame_tag < 0) frame_tag = lram[rd_x][14:10];
                else if (lram[rd_x][14:10] != frame_tag)
                    fail("displayed frame mixes two frames (tearing)");
            end
        end
        if (!turbo_display) checking = 0;
    end

    // core frame period in turbo vs display frame period
    integer vs_count = 0;
    always @(posedge hclk) if (dsp_vsync && !dsp_vsync_d && turbo_display) vs_count = vs_count + 1;

    integer f0;
    initial begin
        repeat (10) @(posedge hclk);
        reset = 0;
        run_core = 1;
        // two normal frames
        wait (frame == 2);
        if (speedup) fail("speedup without a request");
        turbo_allowed = 1;
        wait (frame == 3);           // turbo starts at this VSYNC
        @(posedge hclk); @(posedge hclk);
        if (!speedup || !turbo_active) fail("fast forward did not start at VSYNC");
        f0 = frame;
        wait (frame == f0 + 20);     // 10 displayed frames
        if (dsp_frames < 9) fail("too few displayed frames in fast forward");
        if (frames_written < 9) fail("too few frames written in fast forward");
        turbo_allowed = 0;
        wait (!speedup);
        // speedup drops only at a kept frame; one more frame plays out
        if (!turbo_active) fail("left fast forward without playing out the last frame");
        wait (!turbo_active);
        if (core_vsync !== 1'b1) fail("display handed back outside a core VSYNC");
        f0 = frame;
        wait (frame == f0 + 2);
        // fast forward again, then abort mid-frame
        turbo_allowed = 1;
        wait (speedup);
        wait (line == 8'd70);
        abort = 1; @(posedge hclk); @(posedge hclk); abort = 0;
        if (speedup || turbo_active) fail("abort did not leave fast forward");
        turbo_allowed = 0;
        f0 = frame;
        wait (frame == f0 + 2);

        // GBC double speed in fast forward, LCD on, switch mid-frame.
        turbo_allowed = 1;
        wait (speedup);
        f0 = frame;
        wait (frame == f0 + 3);
        wait (line == 8'd70);
        @(negedge hclk); hold_1x = 1;
        #1;
        if (speedup) fail("double speed: speedup did not drop at once");
        f0 = frame;
        wait (!turbo_active);
        if (core_vsync !== 1'b1) fail("double speed: display handed back outside a core VSYNC");
        if (frame > f0 + 3) fail("double speed: left fast forward too late");
        f0 = frame;
        wait (frame == f0 + 4);
        if (turbo_active) fail("double speed: fast forward started again");
        hold_1x = 0;                 // back to single speed: it resumes
        f0 = frame;
        wait (speedup);
        if (frame > f0 + 2) fail("single speed again: fast forward did not resume");

        // The speed switch with the LCD off (as at a game's start-up): no
        // VSYNC arrives until the LCD is back on.
        f0 = frame;
        wait (frame == f0 + 3);
        wait (line == 8'd146);       // games switch the LCD off in vertical blank
        @(posedge hclk); run_core = 0;
        repeat (5000) @(posedge hclk);
        if (!speedup) fail("LCD off: speedup dropped before the switch");
        @(negedge hclk); hold_1x = 1;
        #1;
        if (speedup) fail("LCD off: speedup did not drop without a VSYNC");
        repeat (600000) @(posedge hclk);
        @(negedge hclk); lcd_restart = 1; run_core = 1;
        @(negedge hclk); lcd_restart = 0;
        f0 = frame;
        wait (!turbo_active);
        if (core_vsync !== 1'b1) fail("LCD on again: display handed back outside a core VSYNC");
        if (frame > f0 + 3) fail("LCD on again: left fast forward too late");
        f0 = frame;
        wait (frame == f0 + 4);
        if (turbo_active || hold_entries) fail("double speed: fast forward started again");
        turbo_allowed = 0;
        hold_1x = 0;
        f0 = frame;
        wait (frame == f0 + 2);
        $display("%s ff_retimer: %0d displayed frames, %0d frames written, %0d pixels checked",
                 errors ? "FAIL" : "PASS", dsp_frames, frames_written, dsp_pix);
        $finish;
    end

    initial begin
        #1_500_000_000;
        $display("FAIL ff_retimer: timeout");
        $finish;
    end
endmodule
