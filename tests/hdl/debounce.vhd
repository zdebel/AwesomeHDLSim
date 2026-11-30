-- The output follows the input only after it has been stable for STABLE cycles.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity debounce is
  generic (
    STABLE : positive := 4
  );
  port (
    clk  : in  std_logic;
    din  : in  std_logic;
    dout : out std_logic
  );
end entity;

architecture rtl of debounce is
  signal count : unsigned(15 downto 0) := (others => '0');
  signal state : std_logic := '0';
begin
  process (clk)
  begin
    if rising_edge(clk) then
      if din = state then
        count <= (others => '0');
      elsif count = STABLE - 1 then
        state <= din;
        count <= (others => '0');
      else
        count <= count + 1;
      end if;
    end if;
  end process;

  dout <= state;
end architecture;
