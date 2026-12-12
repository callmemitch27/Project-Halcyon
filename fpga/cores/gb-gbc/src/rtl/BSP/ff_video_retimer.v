// ff_video_retimer.v
//
// Fast forward (turbo) for the GB/GBC core: decides when the emulator runs at
// 2x and keeps the panel at its normal rate while it does.
//
// The panel is locked to the core's LCD timing (ST7785_panel_master restarts
// its scan on every GB VSYNC and buffers only about six rows), so a core
// running at 2x cannot drive it directly. In turbo:
//
// - Write side (to the PSRAM frame buffer): the core's own timing, with the
//   pixel writes of every other frame dropped. The kept frames are written at
//   2x.
// - Display side (panel, frame buffer reader, OSD): a 1x copy of the GB LCD
//   timing that starts one line (DELAY hclk) after each kept frame's VSYNC
//   and lasts exactly two 2x core frames. Its pixels are read back from PSRAM
//   (turbo_display tells vid_system_top to use them). The writer always stays
//   ahead of the reader: line k is written by 912*k + 504 hclk after the
//   kept VSYNC and read at DELAY + 1824*k + 960 or later.
//
// Turbo starts and stops only at a core VSYNC, so the panel never sees a
// partial frame. Leaving turbo lets the last kept frame play out at 1x on the
// generated timing, then hands the display back to the core at the next
// VSYNC, while both are in vertical blank. A core reset or save state
// (abort) drops turbo at once; the maintenance video mux covers the screen
// then.
//
// GBC double speed (hold_1x) is not supported yet: speedup drops at once,
// with no VSYNC needed (games switch speed with the LCD off), so the core
// never runs a double speed cycle at 2x. The display side then leaves turbo
// by the normal path at the next kept VSYNC, with the core at 1x (the writer
// still stays ahead of the reader), and turbo does not start again until
// hold_1x clears.
//
// Outside turbo every output equals its input, so the normal picture path is
// unchanged.

module ff_video_retimer #(
    parameter [10:0] LINE  = 11'd1824,  // hclk per GB line at 1x (456 dots x 4)
    parameter [10:0] DELAY = 11'd1824   // kept VSYNC to generated VSYNC
)
(
    input               hclk,
    input               reset,
    input               turbo_allowed,   // MCU request, already gated by the core
    input               abort,           // core reset or save state: leave now
    input               hold_1x,         // GBC double speed: core stays at 1x

    input               in_clkena,
    input       [1:0]   in_mode,
    input               in_vsync,
    input               in_on,
    input       [14:0]  in_data,

    output              speedup,         // to speedcontrol
    output              turbo_active,    // turbo or its last 1x frame
    output              turbo_display,   // display pixels come from PSRAM

    output              wr_clkena,
    output      [1:0]   wr_mode,
    output              wr_vsync,
    output      [14:0]  wr_data,

    output              dsp_clkena,
    output      [1:0]   dsp_mode,
    output              dsp_vsync,
    output              dsp_on,
    output      [14:0]  dsp_data
);

    localparam S_NORMAL = 2'd0, S_TURBO = 2'd1, S_EXIT = 2'd2;
    reg [1:0] state = S_NORMAL;
    reg keep = 1'b1;   // the current core frame goes to the frame buffer
    reg speedup_r = 1'b0;
    assign speedup = speedup_r & ~hold_1x;
    wire want = turbo_allowed & ~hold_1x;

    reg in_vsync_d = 1'b0;
    always @(posedge hclk) in_vsync_d <= in_vsync;
    wire vsync_rise = in_vsync & ~in_vsync_d;

    // Generated 1x timing. gen_line 0 is the VSYNC line, 1..144 are GB lines
    // 0..143, 145..153 vertical blank; after 153 it idles until the next start.
    reg        gen_run = 1'b0;
    reg [7:0]  gen_line = 8'd0;
    reg [10:0] gen_dot = 11'd0;
    reg        gen_pending = 1'b0;
    reg [10:0] gen_wait = 11'd0;

    wire gen_start_now = gen_pending && gen_wait == 11'd0;

    always @(posedge hclk) begin
        if (reset || abort) begin
            state       <= S_NORMAL;
            speedup_r   <= 1'b0;
            keep        <= 1'b1;
            gen_run     <= 1'b0;
            gen_pending <= 1'b0;
            gen_line    <= 8'd0;
            gen_dot     <= 11'd0;
        end else begin
            // Start the generated frame DELAY after a kept VSYNC.
            if (gen_pending) begin
                if (gen_wait != 11'd0) gen_wait <= gen_wait - 1'b1;
                else begin
                    gen_pending <= 1'b0;
                    gen_run     <= 1'b1;
                    gen_line    <= 8'd0;
                    gen_dot     <= 11'd0;
                end
            end
            if (gen_run && !gen_start_now) begin
                if (gen_dot == LINE - 1'b1) begin
                    gen_dot <= 11'd0;
                    if (gen_line == 8'd153) gen_run <= 1'b0;
                    else gen_line <= gen_line + 1'b1;
                end else
                    gen_dot <= gen_dot + 1'b1;
            end

            case (state)
            S_NORMAL:
                if (vsync_rise && want && in_on) begin
                    state       <= S_TURBO;
                    speedup_r   <= 1'b1;
                    keep        <= 1'b1;
                    gen_pending <= 1'b1;
                    gen_wait    <= DELAY - 1'b1;
                end
            S_TURBO:
                if (vsync_rise) begin
                    keep <= ~keep;
                    if (!keep) begin            // this frame is kept
                        gen_pending <= 1'b1;
                        gen_wait    <= DELAY - 1'b1;
                        if (!want) begin
                            speedup_r <= 1'b0;  // shown at 1x, then normal
                            state   <= S_EXIT;
                        end
                    end
                end
            S_EXIT:
                if (vsync_rise) begin
                    state <= S_NORMAL;
                    keep  <= 1'b1;
                end
            default: state <= S_NORMAL;
            endcase
        end
    end

    assign turbo_active  = state != S_NORMAL;
    assign turbo_display = turbo_active;

    // Write side: core timing, pixels of skipped frames dropped.
    assign wr_clkena = in_clkena & (!turbo_active | keep);
    assign wr_mode   = in_mode;
    assign wr_vsync  = in_vsync;
    assign wr_data   = in_data;

    // Generated GB LCD timing (mode 2: dots 0-79, mode 3: 80-239 with one
    // pixel every 4 hclk, mode 0 after; mode 1 in vertical blank).
    wire gen_visible = gen_run && gen_line >= 8'd1 && gen_line <= 8'd144;
    wire gen_mode2   = gen_visible && gen_dot < 11'd320;
    wire gen_mode3   = gen_visible && gen_dot >= 11'd320 && gen_dot < 11'd960;
    wire gen_pixel   = gen_mode3 && gen_dot[1:0] == 2'd0;
    wire [1:0] gen_mode = gen_mode2 ? 2'b10 : gen_mode3 ? 2'b11 :
                          (gen_run && !gen_visible) ? 2'b01 : 2'b00;
    wire gen_vsync   = gen_run && gen_line == 8'd0;

    assign dsp_clkena = turbo_active ? gen_pixel : in_clkena;
    assign dsp_mode   = turbo_active ? gen_mode  : in_mode;
    assign dsp_vsync  = turbo_active ? gen_vsync : in_vsync;
    assign dsp_on     = in_on;
    assign dsp_data   = in_data;   // replaced by the PSRAM pixel in turbo

endmodule
