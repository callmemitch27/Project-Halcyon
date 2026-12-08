// link_net_cdc.v: wireless link cable, clock crossing between the system
// monitor UART (gclk) and the Game Boy link port (hclk, link.v).
//
// Ported from Shiny Relay 1.1.15 (GPL-3.0), fpga/esp32t/src/rtl/BSP/
// link_net_cdc.v. Changes for Project Halcyon: only the link commands are
// kept (Shiny Relay's cart power cycle, cart engine and boot image commands
// are gone); the hclk side talks to link.v through the net_ctl / net_sts
// bundles; a CONFIG command is echoed back as event 0 so the ESP32 can tell
// that this bitstream has the bridge; the event queue is kept in registers
// (block RAM is full).
//
// Commands (ESP32 -> FPGA, UART address 0x13, payload [cmd, byte]):
//   1 MASTER_REPLY  complete the held master transfer with byte
//   2 SLAVE_XFER    offer the peer master's byte to the port
//   3 CONFIG        bit 0 link on, bit 2 write barrier, bit 3 standing offers
//   4 MASTER_DROP   release the held (abandoned) master without completing it
//   6 SLAVE_WITHDRAW take back a standing offer
// Events (FPGA -> ESP32, system monitor channel 14, payload [event, byte]):
//   0 CONFIG echo (byte = the CONFIG byte now in force), 1-7 from link.v.
//
// Commands arrive at most once per UART packet (hundreds of microseconds
// apart), so a toggle handshake with the payload held stable is enough.
// Events can be produced back to back by the CPU and each takes a UART
// packet, so the hclk side queues up to 16 and hands them over one at a
// time. Pokemon Gold/Silver's partner search makes six events in ~20 us; a
// 4-deep queue lost the MASTER (Shiny Relay 18.17). ARMED / DISARM are only
// hints, so when the queue is nearly full they are dropped to keep room for
// the events that must arrive.

module link_net_cdc (
    input             gclk,
    input             g_reset,          // active high, gclk domain
    input             hclk,
    input             h_reset,          // active high, hclk domain

    // gclk side: ESP32 command (system_monitor RX address 0x13)
    input             g_cmd_valid,      // one-cycle pulse
    input       [7:0] g_cmd,
    input       [7:0] g_cmd_byte,

    // gclk side: next event for system_monitor TX channel 14
    output reg        g_ev_valid,       // high until g_ev_taken
    output reg  [2:0] g_ev_type,
    output reg  [7:0] g_ev_byte,
    input             g_ev_taken,       // one-cycle pulse after the packet is sent

    // hclk side: to / from link.v (bit layout in link.v)
    output     [22:0] h_net_ctl,
    input      [14:0] h_net_sts
);

    // ---------------- commands: gclk -> hclk ----------------
    reg       g_cmd_tog = 1'b0;
    reg [7:0] g_cmd_r = 8'd0;
    reg [7:0] g_cmd_byte_r = 8'd0;

    always @(posedge gclk or posedge g_reset) begin
        if (g_reset) begin
            g_cmd_tog    <= 1'b0;
            g_cmd_r      <= 8'd0;
            g_cmd_byte_r <= 8'd0;
        end else if (g_cmd_valid) begin
            g_cmd_r      <= g_cmd;
            g_cmd_byte_r <= g_cmd_byte;
            g_cmd_tog    <= ~g_cmd_tog;
        end
    end

    reg [2:0] h_cmd_sync = 3'd0;
    wire h_cmd_new = h_cmd_sync[2] ^ h_cmd_sync[1];

    reg       h_net_en = 1'b0;
    reg       h_barrier_en = 1'b0;
    reg       h_standing_en = 1'b0;
    reg       h_master_reply_pend = 1'b0;
    reg       h_master_reply_drop = 1'b0;
    reg [7:0] h_master_reply_byte = 8'd0;
    reg       h_slave_xfer_pend = 1'b0;
    reg [7:0] h_slave_xfer_byte = 8'd0;
    reg       h_slave_withdraw_pend = 1'b0;
    reg       h_cfg_echo = 1'b0;           // a CONFIG to report as event 0
    reg [7:0] h_cfg_byte = 8'd0;

    assign h_net_ctl = {h_slave_withdraw_pend, h_slave_xfer_byte, h_slave_xfer_pend,
                        h_master_reply_byte, h_master_reply_drop, h_master_reply_pend,
                        h_standing_en, h_barrier_en, h_net_en};

    wire       h_master_reply_ack   = h_net_sts[0];
    wire       h_slave_xfer_ack     = h_net_sts[1];
    wire       h_slave_withdraw_ack = h_net_sts[2];
    wire       h_ev_valid           = h_net_sts[3];
    wire [2:0] h_ev_type            = h_net_sts[6:4];
    wire [7:0] h_ev_byte            = h_net_sts[14:7];

    // ---------------- events: hclk -> gclk ----------------
    (* syn_ramstyle = "registers" *) reg [10:0] h_fifo [0:15];
    reg [3:0]  h_wr = 4'd0;
    reg [3:0]  h_rd = 4'd0;
    reg [4:0]  h_count = 5'd0;
    reg        h_busy = 1'b0;          // an event is handed over, waiting for ack
    reg        h_ev_tog = 1'b0;
    reg [10:0] h_ev_hold = 11'd0;
    reg [2:0]  h_ack_sync = 3'd0;
    reg        g_ack_tog = 1'b0;
    wire       h_ack_new = h_ack_sync[2] ^ h_ack_sync[1];

    // 1 ARMED / 2 DISARM are hints: keep the last 4 slots for the others. The
    // CONFIG echo waits for a cycle without a port event and for a free slot
    // below the hint limit.
    wire h_ev_hint  = (h_ev_type == 3'd1) || (h_ev_type == 3'd2);
    wire h_push_ev  = h_ev_valid && (h_ev_hint ? (h_count < 5'd12) : (h_count != 5'd16));
    wire h_push_cfg = !h_ev_valid && h_cfg_echo && (h_count < 5'd12);
    wire h_push     = h_push_ev || h_push_cfg;
    wire h_send     = !h_busy && (h_count != 5'd0);

    always @(posedge hclk or posedge h_reset) begin
        if (h_reset) begin
            h_cmd_sync            <= 3'd0;
            h_net_en              <= 1'b0;
            h_barrier_en          <= 1'b0;
            h_standing_en         <= 1'b0;
            h_master_reply_pend   <= 1'b0;
            h_master_reply_drop   <= 1'b0;
            h_master_reply_byte   <= 8'd0;
            h_slave_xfer_pend     <= 1'b0;
            h_slave_xfer_byte     <= 8'd0;
            h_slave_withdraw_pend <= 1'b0;
            h_cfg_echo            <= 1'b0;
            h_cfg_byte            <= 8'd0;
        end else begin
            h_cmd_sync <= {h_cmd_sync[1:0], g_cmd_tog};

            if (h_master_reply_ack)   h_master_reply_pend   <= 1'b0;
            if (h_slave_xfer_ack)     h_slave_xfer_pend     <= 1'b0;
            if (h_slave_withdraw_ack) h_slave_withdraw_pend <= 1'b0;
            if (h_push_cfg)           h_cfg_echo            <= 1'b0;

            if (h_cmd_new) begin
                case (g_cmd_r)
                    8'd1: begin
                        h_master_reply_pend <= 1'b1;
                        h_master_reply_byte <= g_cmd_byte_r;
                        h_master_reply_drop <= 1'b0;
                    end
                    8'd2: begin
                        h_slave_xfer_pend <= 1'b1;
                        h_slave_xfer_byte <= g_cmd_byte_r;
                    end
                    8'd3: begin
                        h_net_en      <= g_cmd_byte_r[0];
                        h_barrier_en  <= g_cmd_byte_r[0] & g_cmd_byte_r[2];
                        h_standing_en <= g_cmd_byte_r[0] & g_cmd_byte_r[3];
                        h_cfg_echo    <= 1'b1;
                        h_cfg_byte    <= g_cmd_byte_r & 8'h0D;
                        if (!g_cmd_byte_r[0]) begin
                            h_master_reply_pend   <= 1'b0;
                            h_slave_xfer_pend     <= 1'b0;
                            h_slave_withdraw_pend <= 1'b0;
                        end
                    end
                    8'd4: begin                        // abandoned master, peer did not exchange
                        h_master_reply_pend <= 1'b1;
                        h_master_reply_drop <= 1'b1;
                    end
                    8'd6: h_slave_withdraw_pend <= 1'b1;
                    default: ;
                endcase
            end
        end
    end

    always @(posedge hclk or posedge h_reset) begin
        if (h_reset) begin
            h_wr       <= 4'd0;
            h_rd       <= 4'd0;
            h_count    <= 5'd0;
            h_busy     <= 1'b0;
            h_ev_tog   <= 1'b0;
            h_ev_hold  <= 11'd0;
            h_ack_sync <= 3'd0;
        end else begin
            h_ack_sync <= {h_ack_sync[1:0], g_ack_tog};

            if (h_send) begin
                h_ev_hold <= h_fifo[h_rd];
                h_rd      <= h_rd + 4'd1;
                h_ev_tog  <= ~h_ev_tog;
                h_busy    <= 1'b1;
            end else if (h_busy && h_ack_new) begin
                h_busy <= 1'b0;
            end
            if (h_push) h_wr <= h_wr + 4'd1;
            h_count <= h_count + (h_push ? 5'd1 : 5'd0) - (h_send ? 5'd1 : 5'd0);
        end
    end

    // The queue itself has no reset (registers, written only on a push).
    always @(posedge hclk) begin
        if (h_push) h_fifo[h_wr] <= h_push_ev ? {h_ev_type, h_ev_byte} : {3'd0, h_cfg_byte};
    end

    reg [2:0] g_ev_sync = 3'd0;
    wire g_ev_new = g_ev_sync[2] ^ g_ev_sync[1];

    always @(posedge gclk or posedge g_reset) begin
        if (g_reset) begin
            g_ev_sync  <= 3'd0;
            g_ev_valid <= 1'b0;
            g_ev_type  <= 3'd0;
            g_ev_byte  <= 8'd0;
            g_ack_tog  <= 1'b0;
        end else begin
            g_ev_sync <= {g_ev_sync[1:0], h_ev_tog};
            if (g_ev_new) begin
                g_ev_valid <= 1'b1;
                g_ev_type  <= h_ev_hold[10:8];
                g_ev_byte  <= h_ev_hold[7:0];
            end else if (g_ev_valid && g_ev_taken) begin
                g_ev_valid <= 1'b0;
                g_ack_tog  <= ~g_ack_tog;
            end
        end
    end

endmodule
