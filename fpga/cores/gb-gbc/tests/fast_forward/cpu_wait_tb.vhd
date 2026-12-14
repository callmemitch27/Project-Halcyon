-- GB CPU (GBse/T80) with a wait state on every access, the way the virtual
-- cart cache stalls the CPU when fast forward runs a double speed game (CPU
-- clock enable on every hclk, no spare tick for the cache lookup). The program
-- must give the same results with and without the wait states.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
library work;
use work.pBus_savestates.all;

entity cpu_wait_tb is
end entity;

architecture sim of cpu_wait_tb is
   type tmem is array (0 to 65535) of std_logic_vector(7 downto 0);
   -- 0000 LD SP,$DFD6 / ADD SP,-6 / LD ($C000),SP / ADD SP,+5 /
   -- LD ($C002),SP / LD HL,SP+3 / LD A,L / LD ($C004),A / LD A,H /
   -- LD ($C005),A / JR -2
   constant program : tmem := (
      16#00# => x"31", 16#01# => x"D6", 16#02# => x"DF",
      16#03# => x"E8", 16#04# => x"FA",
      16#05# => x"08", 16#06# => x"00", 16#07# => x"C0",
      16#08# => x"E8", 16#09# => x"05",
      16#0A# => x"08", 16#0B# => x"02", 16#0C# => x"C0",
      16#0D# => x"F8", 16#0E# => x"03",
      16#0F# => x"7D", 16#10# => x"EA", 16#11# => x"04", 16#12# => x"C0",
      16#13# => x"7C", 16#14# => x"EA", 16#15# => x"05", 16#16# => x"C0",
      16#17# => x"18", 16#18# => x"FE",
      others => x"00");
   constant expect : tmem := (
      16#C000# => x"D0", 16#C001# => x"DF",   -- DFD6 - 6
      16#C002# => x"D5", 16#C003# => x"DF",   -- DFD0 + 5
      16#C004# => x"D8", 16#C005# => x"DF",   -- HL = DFD5 + 3
      others => x"00");

   signal clk     : std_logic := '0';
   signal done    : boolean := false;
   signal reset_n : std_logic := '0';
   signal ss_rst  : std_logic := '1';

   signal okv     : std_logic_vector(0 to 1) := "00";
begin
   clk <= not clk after 5 ns when not done;

   runs : for mode in 0 to 1 generate
      signal mem      : tmem := program;
      signal wait_n   : std_logic;
      signal waited   : std_logic := '0';
      signal addr     : std_logic_vector(15 downto 0);
      signal di, do_s : std_logic_vector(7 downto 0);
      signal wr_n, mreq_n : std_logic;
      signal tstate   : std_logic_vector(2 downto 0);
      signal ss_dout  : std_logic_vector(BUS_buswidth-1 downto 0);
   begin
      -- like cart_wait: low on the first clock of T2, high on the next
      wait_n <= '0' when mode = 1 and tstate = "010" and waited = '0' else '1';
      di <= mem(to_integer(unsigned(addr)));

      process (clk)
      begin
         if rising_edge(clk) then
            if tstate = "010" then waited <= '1'; else waited <= '0'; end if;
            if reset_n = '1' and wr_n = '0' and mreq_n = '0' then
               mem(to_integer(unsigned(addr))) <= do_s;
            end if;
         end if;
      end process;

      cpu : entity work.GBse
         port map (
            RESET_n => reset_n, CLK_n => clk, CLKEN => '1', WAIT_n => wait_n,
            INT_n => '1', NMI_n => '1', BUSRQ_n => '1',
            M1_n => open, MREQ_n => mreq_n, IORQ_n => open, RD_n => open, WR_n => wr_n,
            RFSH_n => open, HALT_n => open, BUSAK_n => open, STOP => open,
            WRITE_CYCLE => open, TSTATE1 => open, TSTATE2 => open, TSTATE3 => open, TSTATE4 => open,
            TSTATEo => tstate, A => addr, DI => di, DO => do_s, isGBC => '1',
            SaveStateBus_Din => (others => '0'), SaveStateBus_Adr => (others => '0'),
            SaveStateBus_wren => '0', SaveStateBus_rst => ss_rst, SaveStateBus_Dout => ss_dout);

      process
         variable fails : integer := 0;
      begin
         wait until done;
         for a in 16#C000# to 16#C005# loop
            if mem(a) /= expect(a) then
               report "mode " & integer'image(mode) & ": $" & to_hstring(to_unsigned(a, 16)) &
                      " = " & to_hstring(mem(a)) & ", expected " & to_hstring(expect(a)) severity error;
               fails := fails + 1;
            end if;
         end loop;
         if fails = 0 then
            report "mode " & integer'image(mode) & " (wait states " & boolean'image(mode = 1) & ") ok";
            okv(mode) <= '1';
         end if;
         wait;
      end process;
   end generate;

   process
   begin
      wait for 40 ns;
      ss_rst <= '0';
      wait for 40 ns;
      reset_n <= '1';
      wait for 20 us;
      done <= true;
      wait for 10 ns;
      if okv = "11" then
         report "PASS cpu_wait";
      else
         report "FAIL cpu_wait" severity failure;
      end if;
      wait;
   end process;
end architecture;
