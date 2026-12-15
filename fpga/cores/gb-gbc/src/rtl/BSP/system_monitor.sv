// system_monitor.v

module system_monitor(
    // ModRetro 18.9-18.14 board support
    input               appear_off,      // power switch off on USB power
    input               VERSION_DET,     // 1 = original board, 0 = revised board
    output              POWERED_BY_LIPO,
    input reload_allowed,
    output reload_n, reload_hold,
    output gg_cheat_request,
    output [47:0] gg_cheat_payload,
    // Wireless link cable (link_net_cdc.v): commands on UART address 0x13,
    // events on TX channel 14.
    output              link_cmd_valid,
    output      [7:0]   link_cmd,
    output      [7:0]   link_cmd_byte,
    input               link_ev_valid,
    input       [2:0]   link_ev_type,
    input       [7:0]   link_ev_byte,
    output              link_ev_taken,
    input               clk,
    input               reset,
    input               BTN_A,
    input               BTN_B,
    input               BTN_DPAD_DOWN,
    input               BTN_DPAD_LEFT,
    input               BTN_DPAD_RIGHT,
    input               BTN_DPAD_UP,
    input               BTN_MENU, // pressed = 0
    input               BTN_SEL,
    input               BTN_START,
    // Controls external mux into ADC
    output  reg         menuDisabled,
    output  reg         ADC_SEL,
    output  reg         hAdcReq_ext,
    input               LCD_INIT_DONE,
    output  reg         LCD_PWM,
    output  reg         LCD_BACKLIGHT_INIT = 1'd0,
    input               hAdcReady_r1,
    input   [13:0]      hAdcValue_r1,
    input   [8:0]       hButtons,
    output  reg [8:0]   MCU_buttons,
    input   [6:0]       hVolume,
    input   [7:0]       pmic_sys_status,
    input               hHeadphones,
    input               gSecondEna,
    input               gHalfSecondEna,
    input       [12:0]  bl_count,        // free-running gClk count for the backlight PWM
    output  reg         low_battery,
    output  reg         LED_Green,
    output  reg         LED_Red,
    output  reg         LED_Yellow,
    output  reg         LED_White,
    output  reg [15:0]  system_control,
    output  reg         color_temp_night, // colour temperature style (UART 0x15, byte 0 bit 0): 1 night, 0 classic
    output  reg         turbo_request,   // fast forward (UART 0x14, byte 0 bit 0)
    output  reg [31:0]  debug_system,
    output  reg [63:0]  paletteBGIn,
    output  reg [63:0]  paletteOBJ0In,
    output  reg [63:0]  paletteOBJ1In,
    input               gbc_mode,
    input   [63:0]      gpd,
    input   [7:0]       uart_rx_data,
    input               uart_rx_val,
    input               uart_tx_busy,
    output  [7:0]       uart_tx_data,
    output              uart_tx_val,

    output              cart_request_valid,
    input               cart_request_ready,
    output  [2:0]       cart_request_operation,
    output  [7:0]       cart_request_tag,
    output  [15:0]      cart_request_address,
    output  [7:0]       cart_request_value,
    output  [15:0]      cart_request_aux_address,
    output  [7:0]       cart_request_aux_value,

    input               cart_response_valid,
    output              cart_response_ready,
    input   [2:0]       cart_response_operation,
    input   [7:0]       cart_response_tag,
    input   [3:0]       cart_response_status,
    input   [2:0]       cart_response_count,
    input   [31:0]      cart_response_data,
    input               cart_stream_event_valid,
    output              cart_stream_event_ready,
    input   [7:0]       cart_stream_event_sequence,
    input   [31:0]      cart_stream_event_crc32,
    output              cart_stream_ack_valid,
    output  [7:0]       cart_stream_ack_sequence,
    input               cart_session_active,

    input               audio_snapshot_toggle_x,
    input               audio_snapshot_ready_x,
    input [79:0]        audio_snapshot_status_x,
    input [79:0]        audio_snapshot_codec_x
);

    wire    [7:0]   rx_length;
    wire    [6:0]   rx_address;
    wire    [79:0]  rx_data;
    wire            rx_data_val;
    localparam integer NUM_CH = 15;
    wire [$clog2(NUM_CH)-1:0] tx_channel;
    wire write_done;

    wire cart_request_is_write_range = rx_data[58:56] == 3'h7;
    wire cart_request_encoding_valid =
        (rx_data[63:59] == 5'd0) &&
        (cart_request_is_write_range || (rx_data[23:0] == 24'd0));
    reg cart_request_pending = 1'b0;
    reg [2:0] cart_request_operation_reg = 3'd0;
    reg [7:0] cart_request_tag_reg = 8'd0;
    reg [15:0] cart_request_address_reg = 16'd0;
    reg [7:0] cart_request_value_reg = 8'd0;
    reg [15:0] cart_request_aux_address_reg = 16'd0;
    reg [7:0] cart_request_aux_value_reg = 8'd0;

    assign cart_request_valid = cart_request_pending;
    assign cart_request_operation = cart_request_operation_reg;
    assign cart_request_tag = cart_request_tag_reg;
    assign cart_request_address = cart_request_address_reg;
    assign cart_request_value = cart_request_value_reg;
    assign cart_request_aux_address = cart_request_aux_address_reg;
    assign cart_request_aux_value = cart_request_aux_value_reg;
    assign cart_stream_ack_valid = rx_data_val && (rx_address == 7'h10);
    assign cart_stream_ack_sequence = rx_data[7:0];

    always @(posedge clk or posedge reset)
    begin
        if (reset)
        begin
            cart_request_pending <= 1'b0;
            cart_request_operation_reg <= 3'd0;
            cart_request_tag_reg <= 8'd0;
            cart_request_address_reg <= 16'd0;
            cart_request_value_reg <= 8'd0;
            cart_request_aux_address_reg <= 16'd0;
            cart_request_aux_value_reg <= 8'd0;
        end
        else
        begin
            if (cart_request_pending && cart_request_ready)
                cart_request_pending <= 1'b0;
            if (rx_data_val && (rx_address == 7'h0e) &&
                (!cart_request_pending || cart_request_ready))
            begin
                cart_request_operation_reg <= cart_request_encoding_valid
                    ? rx_data[58:56] : 3'h7;
                cart_request_tag_reg <= rx_data[55:48];
                cart_request_address_reg <= rx_data[47:32];
                cart_request_value_reg <= rx_data[31:24];
                cart_request_aux_address_reg <= rx_data[23:8];
                cart_request_aux_value_reg <= rx_data[7:0];
                cart_request_pending <= 1'b1;
            end
        end
    end
    assign cart_response_ready = write_done && (tx_channel == 10);

    reg cart_response_valid_d = 1'b0;
    always @(posedge clk or posedge reset)
        if (reset)
            cart_response_valid_d <= 1'b0;
        else
            cart_response_valid_d <= cart_response_valid;
    wire cart_response_new = cart_response_valid & ~cart_response_valid_d;

    assign cart_stream_event_ready = write_done && (tx_channel == 13);
    reg cart_stream_event_valid_d = 1'b0;
    always @(posedge clk or posedge reset)
        if (reset)
            cart_stream_event_valid_d <= 1'b0;
        else
            cart_stream_event_valid_d <= cart_stream_event_valid;
    wire cart_stream_event_new = cart_stream_event_valid &
                                 ~cart_stream_event_valid_d;

    reg audio_snapshot_toggle_meta = 1'b0;
    reg audio_snapshot_toggle_sync = 1'b0;
    reg audio_snapshot_toggle_seen = 1'b0;
    reg audio_snapshot_ready_meta = 1'b0;
    reg audio_snapshot_ready_sync = 1'b0;
    reg [79:0] audio_snapshot_status = 80'd0;
    reg [79:0] audio_snapshot_codec = 80'd0;
    always @(posedge clk or posedge reset)
    begin
        if (reset)
        begin
            audio_snapshot_toggle_meta <= 1'b0;
            audio_snapshot_toggle_sync <= 1'b0;
            audio_snapshot_toggle_seen <= 1'b0;
            audio_snapshot_ready_meta <= 1'b0;
            audio_snapshot_ready_sync <= 1'b0;
            audio_snapshot_status <= 80'd0;
            audio_snapshot_codec <= 80'd0;
        end
        else
        begin
            audio_snapshot_toggle_meta <= audio_snapshot_toggle_x;
            audio_snapshot_toggle_sync <= audio_snapshot_toggle_meta;
            audio_snapshot_ready_meta <= audio_snapshot_ready_x;
            audio_snapshot_ready_sync <= audio_snapshot_ready_meta;
            if (audio_snapshot_toggle_sync != audio_snapshot_toggle_seen)
            begin
                audio_snapshot_toggle_seen <= audio_snapshot_toggle_sync;
                audio_snapshot_status <= audio_snapshot_status_x;
                audio_snapshot_codec <= audio_snapshot_codec_x;
            end
        end
    end

    reg [15:0] btnMenu_sr;
    reg btnMenu_r1;
    reg btnMenu_r2;

    reg [15:0] btnDown_sr;
    reg btnDown_r1;
    reg btnDown_r2;

    reg [15:0] btnUp_sr;
    reg btnUp_r1;
    reg btnUp_r2;

    reg [15:0] btnLeft_sr;
    reg btnLeft_r1;
    reg btnLeft_r2;

    reg [15:0] btnRight_sr;
    reg btnRight_r1;
    reg btnRight_r2;

    reg btnStart_r1;
    reg btnStart_r2;
    reg btnSelect_r1;
    reg btnSelect_r2;
    reg btnA_r1;
    reg btnA_r2;
    reg btnB_r1;
    reg btnB_r2;

    reg pressed;
    reg [3:0] brightness = 4'd3;
    reg [1:0] blockBrightnessReceive;

    reg request_buttons  = 1'b0;
    reg request_version  = 1'b0;
    reg updateBrightness = 1'b0;
    reg request_gpd     = 1'b0;

    reg lowpowerBacklight = 1'b0;
    reg [3:0] lowerpowerOldBL;
    reg request_SystemStatusExtended = 1'b0;

    reg [13:0] volt;
    wire       bat_is_LI;
   // ModRetro 18.14: raw ADC thresholds by board (VERSION_DET 1 = original,
   // 0 = revised). Original-board values are the pre-18.9 ones.
   // Red LED and low-battery icon: about 20% AA / 17% LiPo.
   wire [13:0] low_battery_threshold = VERSION_DET
       ? (bat_is_LI ? 14'd1182 : 14'd1071)
       : (bat_is_LI ? 14'd1238 : 14'd1118);
   // AA power save entry and recovery (separate recovery level avoids toggling).
   wire [13:0] power_save_enter_threshold = VERSION_DET ? 14'd979 : 14'd1019;
   wire [13:0] power_save_exit_threshold  = VERSION_DET ? 14'd1293 : 14'd1357;
   wire [13:0] VOLTAGE_1V8 = VERSION_DET ? 14'd700 : 14'd646;

    always@(posedge clk or posedge reset)
    begin
        if(reset) begin
            system_control <= 16'd0;
            color_temp_night <= 1'b0;
            turbo_request  <= 1'b0;
            MCU_buttons    <= 9'd0;
            request_gpd   <= 1'b0;
        end else begin
            request_buttons              <= 1'b0;
            request_version              <= 1'b0;
            updateBrightness             <= 1'b0;
            request_SystemStatusExtended <= 1'b0;

            if (gHalfSecondEna) begin
               LCD_BACKLIGHT_INIT  <= 1'd1;
            end

            if(rx_data_val)
            begin
                if(rx_address == 7'hD) begin
                    request_gpd <= 1'b1;
                end
                if(rx_address == 7'hC) begin
                    if (rx_data[63]) begin
                        paletteOBJ1In <= rx_data[63:0];
                    end else begin
                        paletteOBJ0In <= rx_data[63:0];
                    end
                end
                if(rx_address == 7'hB) begin
                    paletteBGIn <= rx_data[63:0];
                end
                if(rx_address == 7'd9) begin
                    MCU_buttons <= rx_data[8:0];
                end
                if(rx_address == 7'd6) begin
                    request_version <= 1'b1;
                end
                if(rx_address == 7'd5) begin
                    if (blockBrightnessReceive == 2'd0) begin
                        brightness      <=  rx_data[13:0];
                    end else begin
                        blockBrightnessReceive <= blockBrightnessReceive - 1;
                    end
                end
                if(rx_address == 7'd4) begin
                    system_control  <=  rx_data[15:0];
                end
                if(rx_address == 7'h15 && rx_length == 1) begin
                    color_temp_night <= rx_data[0];
                end
                if(rx_address == 7'h14 && rx_length == 1) begin
                    turbo_request   <=  rx_data[0];
                end
                if(rx_address == 7'd2) begin
                    request_buttons <= 1'b1;
                end
            end

            if (menuDisabled) begin
                if((btnLeft_sr[15:0] == 16'h8000)&&~btnMenu_r2) begin
                    if(brightness >= 1)
                    begin
                        brightness <= brightness - 9'd1;
                        pressed <= 1'd0;
                        blockBrightnessReceive <= 2'd3;
                        updateBrightness <= 1'b1;
                    end
                end
                if((btnRight_sr[15:0] == 16'h8000)&&~btnMenu_r2) begin
                    if(brightness != 15)
                    begin
                        pressed <= 1'd0;
                        brightness <= brightness + 9'd1;
                        blockBrightnessReceive <= 2'd3;
                        updateBrightness <= 1'b1;
                    end
                end
            end

            if (lowpowerBacklight) begin
               brightness       <= 4'd0;
               updateBrightness <= 1'b0;
            end

            if (volt >= 700) begin // ~1.8V
               if (~lowpowerBacklight && ~bat_is_LI && volt < power_save_enter_threshold) begin // below 2.55 V
                  request_SystemStatusExtended <= 1'b1;
                  lowpowerBacklight            <= 1'b1;
                  lowerpowerOldBL              <= brightness;
               end

               if (lowpowerBacklight && ~bat_is_LI && volt > power_save_exit_threshold) begin // above 3.4 V
                  request_SystemStatusExtended <= 1'b1;
                  lowpowerBacklight            <= 1'b0;
                  brightness                   <= lowerpowerOldBL;
               end
            end

            if (write_done && tx_channel == 9 && request_gpd) begin
                request_gpd <= 1'b0; // Clear after sending once
            end

        end
    end

    reg menuDown = 1'b0;
    always@(posedge clk)
    begin
        if(reset | appear_off) begin   // ModRetro 18.14: no menu while the unit appears off
            menuDisabled <= 1'b1;
            btnMenu_r1 <= 1'b1; // active-low button: released
            btnMenu_r2 <= 1'b1;
        end else begin
            btnMenu_r1 <= BTN_MENU;
            btnMenu_r2 <= btnMenu_r1;
            btnMenu_sr <= {btnMenu_sr[14:0], btnMenu_r2};
            if(btnMenu_sr[15:0] == 16'h8000) begin
               menuDown <= 1'b1;
            end
            if(btnMenu_sr[15:0] == 16'h7FFF && menuDown) begin
               menuDisabled <= ~menuDisabled;
               menuDown     <= 1'b0;
            end

            if (btnA_r2 | btnB_r2 | btnDown_r2 | btnUp_r2 | btnLeft_r2 | btnRight_r2 | btnSelect_r2 | btnStart_r2) menuDown <= 1'b0;

            btnDown_r1 <= BTN_DPAD_DOWN;
            btnDown_r2 <= btnDown_r1;
            btnDown_sr <= {btnDown_sr[14:0], btnDown_r2};

            btnUp_r1 <= BTN_DPAD_UP;
            btnUp_r2 <= btnUp_r1;
            btnUp_sr <= {btnUp_sr[14:0], btnUp_r2};

            btnLeft_r1 <= BTN_DPAD_LEFT;
            btnLeft_r2 <= btnLeft_r1;
            btnLeft_sr <= {btnLeft_sr[14:0], btnLeft_r2};

            btnRight_r1 <= BTN_DPAD_RIGHT;
            btnRight_r2 <= btnRight_r1;
            btnRight_sr <= {btnRight_sr[14:0], btnRight_r2};

            btnSelect_r1 <= BTN_SEL;
            btnSelect_r2 <= btnSelect_r1;

            btnStart_r1 <= BTN_START;
            btnStart_r2 <= btnStart_r1;

            btnA_r1 <= BTN_A;
            btnA_r2 <= btnA_r1;

            btnB_r1 <= BTN_B;
            btnB_r2 <= btnB_r1;

        end
    end

    // Backlight PWM (Halcyon brightness curve, docs/brightness-curve.md).
    // ModRetro ran its own 8-bit counter: a 256-tick period (32.768 kHz at
    // gClk 8.388608 MHz) with on-time 16*brightness+1 ticks, so the lowest
    // level was one 119 ns pulse. Now the period is 8192 ticks (1.024 kHz),
    // taken from top.v's free-running second counter (bl_count, no counter
    // of its own), in steps of 8 ticks. Menu levels 5 to 16 (brightness 4 to
    // 15) keep ModRetro's duty: 512*brightness+32 ticks, 25.4% to 94.1%.
    // Levels 1 to 4 are darker, in even ratios (about x3.05) from 24 ticks
    // (2.9 us, 0.29%) up to level 5. The level, the table and the output are
    // each registered: this keeps the cost to a few LUTs, the pin glitch-free
    // and gives the placer room to meet pclk (see docs/brightness-curve.md).
    reg [3:0] bl_level;
    always @(posedge clk) bl_level <= brightness[3:0];
    reg [9:0] lcd_on;   // on-time in 8-tick steps
    always @(posedge clk)
`ifdef HALCYON_BL_FROM_LEVEL
        // gb-gbc-next (src/rtl/halcyon_defines.v): the same values, levels 5 to 16
        // taken from the level's bits, which is what fits that core.
        case (bl_level)
            4'd0:  lcd_on <= 10'd3;
            4'd1:  lcd_on <= 10'd9;
            4'd2:  lcd_on <= 10'd28;
            4'd3:  lcd_on <= 10'd85;
            default: lcd_on <= {bl_level, 6'd4};   // 64*level+4: 260 to 964
        endcase
`else
        case (bl_level)
            4'd0:  lcd_on <= 10'd3;
            4'd1:  lcd_on <= 10'd9;
            4'd2:  lcd_on <= 10'd28;
            4'd3:  lcd_on <= 10'd85;
            4'd4:  lcd_on <= 10'd260;
            4'd5:  lcd_on <= 10'd324;
            4'd6:  lcd_on <= 10'd388;
            4'd7:  lcd_on <= 10'd452;
            4'd8:  lcd_on <= 10'd516;
            4'd9:  lcd_on <= 10'd580;
            4'd10: lcd_on <= 10'd644;
            4'd11: lcd_on <= 10'd708;
            4'd12: lcd_on <= 10'd772;
            4'd13: lcd_on <= 10'd836;
            4'd14: lcd_on <= 10'd900;
            default: lcd_on <= 10'd964;
        endcase
`endif
    reg bl_on = 1'b0;
    always @(posedge clk)
        bl_on <= bl_count[12:3] < lcd_on;

    // ModRetro 18.10+: backlight off while the unit appears off.
    assign LCD_PWM = appear_off ? 1'd0 :
                     LCD_INIT_DONE&LCD_BACKLIGHT_INIT ? bl_on : 1'd0;


    // 8.388608Mhz clock -> ~119.2ns
    // 0.005s / 119.2ns = 41946

    localparam ADC_INTERVAL_CYCLES = 'd41946;
    reg [15:0] adc_timer;
    reg [9:0] startup_cnt;            // wait for ~4 seconds to have stable measurements
    reg signed [10:0] startup_select; // measure if AA or lithium is used, negative -> LI, positive -> AA
    reg startup_done = 1'b0;

    always@(posedge clk) begin
        if(adc_timer < ADC_INTERVAL_CYCLES) begin
            adc_timer <= adc_timer + 1'd1;
            hAdcReq_ext <= 'd0;
            // Toggle the mux slightly ahead of starting the measurement
            if (startup_done) begin
                ADC_SEL <= startup_select[10];
            end else if(adc_timer == ADC_INTERVAL_CYCLES - 1000) begin
                ADC_SEL <= ~ADC_SEL;
            end
        end else begin
            adc_timer <= 'd0;
            hAdcReq_ext <= 'd1;
        end
    end

   assign     bat_is_LI = startup_select[10];
   reg [21:0] volt_sum;
   reg [8:0]  volt_cnt;
   reg        transmitVolt;

   assign POWERED_BY_LIPO = bat_is_LI;

   reg blink;

   always@(posedge clk or posedge reset) begin

      if(reset) begin
         low_battery    <= 1'd0;
         LED_Red        <= 1'd0;
         LED_Green      <= 1'd0;
         LED_Yellow     <= 1'd0;
         blink          <= 1'd0;
         volt           <= 14'd0;
         volt_sum       <= 22'd0;
         volt_cnt       <=  9'd0;
         startup_cnt    <= 11'd0;
         startup_select <= 11'd0;
         startup_done   <= 1'b0;
         transmitVolt   <= 1'b0;
      end else begin

         transmitVolt <= 1'b0;

         debug_system <= {1'd0 , startup_select,  6'd0, volt };

         if(hAdcReady_r1) begin
            if (~startup_cnt[9]) begin // wait for ~4 seconds to have stable measurements
               startup_cnt <= startup_cnt + 1'd1;
            end

            if (startup_done) begin // average values for determined type only
               volt_sum <= volt_sum + hAdcValue_r1;
               volt_cnt <= volt_cnt + 1;
            end else if (startup_cnt[9] && hAdcValue_r1 >= 700) begin // measure if AA or lithium is used, negative -> LI, positive -> AA
               if (ADC_SEL) begin
                  startup_select <= startup_select - 1'd1;
               end else begin
                  startup_select <= startup_select + 1'd1;
               end
            end

            if (startup_select > 11'sd127 || startup_select < -11'sd127) begin // determine type based on which delivered higher values for some seconds
               startup_done <= 1'b1;
            end
         end

         if (volt_cnt[8]) begin
            volt_sum    <= 22'd0;
            volt_cnt    <=  9'd0;
            volt        <= volt_sum[21:8];
            transmitVolt <= 1'b1;
         end

         if (gSecondEna) blink <= ~blink;

         low_battery <= 1'd0;
         LED_Red     <= 1'd0;
         LED_Green   <= 1'd0;
         LED_Yellow  <= 1'd0;
         LED_White   <= 1'd0;

         if (volt >= VOLTAGE_1V8) begin

            if (pmic_sys_status[2]) begin // BQ24296M REG08 PG_STAT: input power good

               // ModRetro 18.14: white while REG08 CHRG_STAT says precharge (01) or
               // fast charge (10); the battery voltage crosses a 'full' level
               // repeatedly near full charge, so it isn't used.
               if (bat_is_LI && ((pmic_sys_status[5:4] == 2'b01) ||
                                 (pmic_sys_status[5:4] == 2'b10))) begin
                  LED_White   <= 1'd1;
               end

            end else begin

               if(volt < low_battery_threshold) begin
                  low_battery <= 1'd1;
                  if (blink) LED_Red <= 1'd1;
               end

            end

         end
      end
   end

    wire [6:0] tx_address;
    wire       write;

    wire [13:0] buttons = {
        4'd0,
        menuDisabled,
        ~BTN_MENU,
        BTN_DPAD_DOWN,
        BTN_DPAD_LEFT,
        BTN_DPAD_RIGHT,
        BTN_DPAD_UP,
        BTN_A,
        BTN_B,
        BTN_SEL,
        BTN_START
    };

    wire [13:0] version = {1'd0,1'd1,6'd1,6'd50}; // experimental native states

    wire [9:0] stockChannelsNewDataValid =
    {
        request_gpd,                                  // Game Palette Data
        ~menuDisabled | request_SystemStatusExtended, // System Status Extended
        ~menuDisabled,                                // reserved
        ~menuDisabled | request_version,              // version info
        ~menuDisabled,                                // pmic sys status
        ~menuDisabled,                                // System Control
        ~menuDisabled | updateBrightness,             // Audio + Brightness
        ~menuDisabled | request_buttons,              // Buttons
        (~menuDisabled & transmitVolt & bat_is_LI),   // Lithium
        (~menuDisabled & transmitVolt & ~bat_is_LI)   // AA
    };

    wire audio_snapshot_request_new = rx_data_val && (rx_address == 7'h0f);
    reg audio_snapshot_request_pending = 1'b0;
    reg audio_snapshot_new = 1'b0;
    always @(posedge clk or posedge reset)
    begin
        if (reset)
        begin
            audio_snapshot_request_pending <= 1'b0;
            audio_snapshot_new <= 1'b0;
        end
        else
        begin
            audio_snapshot_new <= 1'b0;
            if (audio_snapshot_request_new)
                audio_snapshot_request_pending <= 1'b1;
            if (audio_snapshot_request_pending && audio_snapshot_ready_sync)
            begin
                audio_snapshot_request_pending <= 1'b0;
                audio_snapshot_new <= 1'b1;
            end
        end
    end

    wire [9:0] maintenance_stock_mask =
        {{7{~cart_session_active}}, 1'b1, {2{~cart_session_active}}};
    // Wireless link cable: request the channel once per event and hold it in
    // link_net_cdc until the packet is sent (link_ev_taken).
    reg link_ev_req_sent = 1'b0;
    always @(posedge clk or posedge reset)
        if (reset)
            link_ev_req_sent <= 1'b0;
        else if (link_ev_taken)
            link_ev_req_sent <= 1'b0;
        else if (link_ev_valid)
            link_ev_req_sent <= 1'b1;
    wire link_ev_req = link_ev_valid & ~link_ev_req_sent;
    assign link_ev_taken = write_done && (tx_channel == 14) && link_ev_req_sent;

    wire [NUM_CH-1:0] channelsNewDataValid =
    {
        link_ev_req,
        cart_stream_event_new,
        audio_snapshot_new,
        audio_snapshot_new,
        cart_response_new,
        stockChannelsNewDataValid & maintenance_stock_mask
    };

    wire [13:0] audio_brightness = {2'd0, brightness, hHeadphones, hVolume};
    wire [13:0] mic_sys_status = {6'd0 , pmic_sys_status};

    wire [7:0] tx_byteCount = (tx_channel == 0) ? 8'd2 : // AA
                              (tx_channel == 1) ? 8'd2 : // Lithium
                              (tx_channel == 2) ? 8'd2 : // Buttons
                              (tx_channel == 3) ? 8'd2 : // Audio + Brightness
                              (tx_channel == 4) ? 8'd2 : // System Control
                              (tx_channel == 5) ? 8'd2 : // pmic sys status
                              (tx_channel == 6) ? 8'd2 : // version info
                              (tx_channel == 7) ? 8'd4 : // reserved
                              (tx_channel == 8) ? 8'd4 : // System Status Extended
                              (tx_channel == 9) ? 8'd8 : // BG Palette Data
                              (tx_channel == 10) ? {5'd0, cart_response_count} + 8'd4 :
                              (tx_channel == 11) ? 8'd10 :
                              (tx_channel == 12) ? 8'd10 :
                              (tx_channel == 13) ? 8'd1 :
                              (tx_channel == 14) ? 8'd2 : // link cable event
                              8'd1;

    wire [7:0] tx_bytepos;

    reg [13:0] telemetry_data;
    always @* begin
        case (tx_channel)
            0, 1: telemetry_data = volt;
            2: telemetry_data = buttons;
            3: telemetry_data = audio_brightness;
            4: telemetry_data = system_control[13:0];
            5: telemetry_data = mic_sys_status;
            6: telemetry_data = version;
            default: telemetry_data = 14'd0;
        endcase
    end
    wire [79:0] audio_tx_snapshot = (tx_channel == 11)
        ? audio_snapshot_status : audio_snapshot_codec;
    reg [7:0] tx_senddata;
    always @* begin
        tx_senddata = 8'd0;
        case (tx_channel)
            0, 1, 2, 3, 4, 5, 6:
                case (tx_bytepos)
                    // ModRetro 18.9: battery packets carry the board in bit 15
                    // (1 = revised board; old firmware reads 0 as the original).
                    0: tx_senddata = {(tx_channel <= 1) ? !VERSION_DET : 1'b0, 1'd0, telemetry_data[13:8]};
                    1: tx_senddata = telemetry_data[7:0];
                    default: tx_senddata = 8'd0;
                endcase
            8: if (tx_bytepos == 0)
                tx_senddata = {6'd0, gbc_mode, lowpowerBacklight};
            9: if (tx_bytepos < 8)
                tx_senddata = gpd[{tx_bytepos[2:0], 3'b000} +: 8];
            10:
                case (tx_bytepos)
                    0: tx_senddata = {5'd0, cart_response_operation};
                    1: tx_senddata = cart_response_tag;
                    2: tx_senddata = {4'd0, cart_response_status};
                    3: tx_senddata = {5'd0, cart_response_count};
                    4: tx_senddata = cart_response_data[7:0];
                    5: tx_senddata = cart_response_data[15:8];
                    6: tx_senddata = cart_response_data[23:16];
                    7: tx_senddata = cart_response_data[31:24];
                    default: tx_senddata = 8'd0;
                endcase
            11, 12:
                case (tx_bytepos)
                    0: tx_senddata = audio_tx_snapshot[79:72];
                    1: tx_senddata = audio_tx_snapshot[71:64];
                    2: tx_senddata = audio_tx_snapshot[63:56];
                    3: tx_senddata = audio_tx_snapshot[55:48];
                    4: tx_senddata = audio_tx_snapshot[47:40];
                    5: tx_senddata = audio_tx_snapshot[39:32];
                    6: tx_senddata = audio_tx_snapshot[31:24];
                    7: tx_senddata = audio_tx_snapshot[23:16];
                    8: tx_senddata = audio_tx_snapshot[15:8];
                    9: tx_senddata = audio_tx_snapshot[7:0];
                    default: tx_senddata = 8'd0;
                endcase
            13: if (tx_bytepos == 0)
                tx_senddata = cart_stream_event_sequence;
            14: tx_senddata = (tx_bytepos == 0) ? {5'd0, link_ev_type} : link_ev_byte;
            default: tx_senddata = 8'd0;
        endcase
    end

    wire uartDisabled;
    wire transport_menu_disabled = menuDisabled && !cart_session_active;

    system_monitor_arbiter
    #(
        .NUM_CH(NUM_CH)
    ) u_system_monitor_arbiter
    (
        .clk(clk),
        .reset(reset),
        .uartDisabled(uartDisabled),
        .menuDisabled(transport_menu_disabled),
        .channelsNewDataValid(channelsNewDataValid),
        .uart_tx_busy(uart_tx_busy),
        .tx_address(tx_address),
        .tx_channel(tx_channel),
        .write_done(write_done),
        .write(write)
    );

    uart_packet_wrapper_tx u_uart_packet_wrapper_tx
    (
        .clk(clk),
        .reset(reset),
        .uart_tx_busy(uart_tx_busy),
        .uart_tx_data(uart_tx_data),
        .uart_tx_val(uart_tx_val),
        .uartDisabled(uartDisabled),
        .menuDisabled(transport_menu_disabled),
        .write(write),
        .write_done(write_done),
        .tx_address(tx_address),
        .tx_byteCount(tx_byteCount),
        .tx_bytepos(tx_bytepos),
        .tx_senddata(tx_senddata)
    );

    uart_packet_wrapper_rx u_uart_packet_wrapper_rx
    (
        .clk(clk),
        .reset(reset),
        .uart_rx_val(uart_rx_val),
        .uart_rx_data(uart_rx_data),
        .uartDisabled(uartDisabled),
        .rx_address(rx_address),
        .rx_length(rx_length),
        .rx_data(rx_data),
        .rx_data_val(rx_data_val)
    );

    wire [23:0] core_boot_address;
    core_reload u_core_reload(.clk(clk), .reset(reset), .allowed(reload_allowed),
        .rx_valid(rx_data_val), .rx_address(rx_address), .rx_length(rx_length), .rx_data(rx_data),
        .reload_n(reload_n), .hold_core(reload_hold), .boot_address(core_boot_address));
    SAMB #(.MODE(2'b00)) u_core_boot(.LOAD(1'b1), .SPIAD(core_boot_address), .ADWSEL(1'b0));
    // RAM cheat codes from the MCU (UART 0x12), as in the Game Gear core.
    assign gg_cheat_request = rx_data_val && rx_address==7'h12 && rx_length==6;
    assign gg_cheat_payload = rx_data[47:0];
    // Wireless link cable command [cmd, byte] (UART 0x13).
    assign link_cmd_valid = rx_data_val && rx_address==7'h13 && rx_length==2;
    assign link_cmd       = rx_data[15:8];
    assign link_cmd_byte  = rx_data[7:0];
endmodule
