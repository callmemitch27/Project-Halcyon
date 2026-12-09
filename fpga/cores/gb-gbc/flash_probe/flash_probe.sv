// Halcyon flash probe: a read-only SPI master on the FPGA's own configuration
// flash (the MSPI pins, free for user logic with -use_mspi_as_gpio 1).
//
// Purpose: find out on real hardware whether a running core can reach the
// configuration flash at all, which flash part it is and whether any write
// protection is set, before anyone designs an on-device core swapper.
//
// It can only ever send five opcodes, all reads, fixed in the table below:
//   0x9F  Read JEDEC ID (3 bytes)
//   0x05  Read Status Register 1
//   0x35  Read Status Register 2
//   0x15  Read Status Register 3
//   0x03  Read Data (24-bit address, 4 bytes)
// There is no Write Enable (0x06), so the flash cannot accept a program,
// erase or status write from this module whatever the inputs are.
//
// SPI mode 0, MSB first. SCK = clk / (2 * HALF_PERIOD); with gClk (about
// 8.4 MHz) and HALF_PERIOD 4 that is about 1 MHz, far below any part's
// limit for 0x03. WP# and HOLD# are driven high so the part is never held.
module flash_probe #(
    parameter integer HALF_PERIOD = 4,   // clk cycles per SCK half period (>= 1)
    parameter integer GAP = 8            // clk cycles with CS# high between commands
) (
    input             clk,
    input             reset,
    input             start,             // pulse: run all five reads
    input      [23:0] address,           // address for the 0x03 read
    output reg        busy = 1'b0,
    output reg        done = 1'b0,       // pulse when the results are valid
    output reg [23:0] jedec = 24'd0,
    output reg  [7:0] sr1 = 8'd0,
    output reg  [7:0] sr2 = 8'd0,
    output reg  [7:0] sr3 = 8'd0,
    output reg [31:0] data = 32'd0,

    output reg        flash_cs_n = 1'b1,
    output reg        flash_sck = 1'b0,
    output reg        flash_mosi = 1'b0,
    input             flash_miso,
    output            flash_wp_n,
    output            flash_hold_n
);
    assign flash_wp_n = 1'b1;
    assign flash_hold_n = 1'b1;

    // Command table: the only opcodes this module can emit.
    localparam [2:0] kCommands = 3'd5;
    reg  [7:0] opcode;
    reg  [2:0] tx_bytes;   // opcode plus address bytes
    reg  [2:0] rx_bytes;
    reg  [2:0] command = 3'd0;
    always_comb begin
        case (command)
            3'd0: begin opcode = 8'h9F; tx_bytes = 3'd1; rx_bytes = 3'd3; end
            3'd1: begin opcode = 8'h05; tx_bytes = 3'd1; rx_bytes = 3'd1; end
            3'd2: begin opcode = 8'h35; tx_bytes = 3'd1; rx_bytes = 3'd1; end
            3'd3: begin opcode = 8'h15; tx_bytes = 3'd1; rx_bytes = 3'd1; end
            default: begin opcode = 8'h03; tx_bytes = 3'd4; rx_bytes = 3'd4; end
        endcase
    end

    localparam [1:0] kIdle = 2'd0, kSelect = 2'd1, kShift = 2'd2, kGap = 2'd3;
    reg  [1:0] state = kIdle;
    reg [23:0] address_r = 24'd0;
    reg [31:0] tx_word = 32'd0;      // opcode and address, MSB first
    reg [31:0] rx_word = 32'd0;
    reg  [5:0] bits_left = 6'd0;     // bits still to clock in this command
    reg  [5:0] tx_bits = 6'd0;       // bits of tx_word still to send
    reg  [7:0] timer = 8'd0;

    always @(posedge clk or posedge reset) begin
        if (reset) begin
            state <= kIdle; busy <= 1'b0; done <= 1'b0; command <= 3'd0;
            flash_cs_n <= 1'b1; flash_sck <= 1'b0; flash_mosi <= 1'b0;
        end else begin
            done <= 1'b0;
            case (state)
                kIdle: begin
                    flash_cs_n <= 1'b1; flash_sck <= 1'b0;
                    if (start) begin
                        busy <= 1'b1; command <= 3'd0; address_r <= address;
                        timer <= GAP[7:0]; state <= kGap;
                    end
                end
                kSelect: begin   // CS# low, first bit on MOSI, wait half a period
                    flash_cs_n <= 1'b0; flash_sck <= 1'b0;
                    tx_word <= (tx_bytes == 3'd4) ? {opcode, address_r} : {opcode, 24'd0};
                    flash_mosi <= opcode[7];
                    tx_bits <= {tx_bytes, 3'd0};
                    bits_left <= {tx_bytes, 3'd0} + {rx_bytes, 3'd0};
                    rx_word <= 32'd0;
                    timer <= HALF_PERIOD[7:0]; state <= kShift;
                end
                kShift: begin
                    if (timer > 8'd1) timer <= timer - 8'd1;
                    else begin
                        timer <= HALF_PERIOD[7:0];
                        if (!flash_sck) begin
                            // Rising edge: the flash samples MOSI, we sample MISO.
                            flash_sck <= 1'b1;
                            if (tx_bits == 6'd0) rx_word <= {rx_word[30:0], flash_miso};
                        end else begin
                            // Falling edge: next bit out.
                            flash_sck <= 1'b0;
                            if (tx_bits != 6'd0) begin
                                tx_bits <= tx_bits - 6'd1;
                                tx_word <= {tx_word[30:0], 1'b0};
                                flash_mosi <= tx_word[30];
                            end else flash_mosi <= 1'b0;
                            if (bits_left == 6'd1) begin
                                flash_cs_n <= 1'b1;
                                case (command)
                                    3'd0: jedec <= rx_word[23:0];
                                    3'd1: sr1 <= rx_word[7:0];
                                    3'd2: sr2 <= rx_word[7:0];
                                    3'd3: sr3 <= rx_word[7:0];
                                    default: data <= rx_word;
                                endcase
                                if (command == kCommands - 3'd1) begin
                                    busy <= 1'b0; done <= 1'b1; state <= kIdle;
                                end else begin
                                    command <= command + 3'd1;
                                    timer <= GAP[7:0]; state <= kGap;
                                end
                            end
                            bits_left <= bits_left - 6'd1;
                        end
                    end
                end
                kGap: begin
                    flash_cs_n <= 1'b1; flash_sck <= 1'b0;
                    if (timer > 8'd1) timer <= timer - 8'd1;
                    else state <= kSelect;
                end
            endcase
        end
    end
endmodule
