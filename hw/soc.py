#!/usr/bin/env python3
"""DE10-Lite DOOM SoC definition (single source for simulation and board).

  hw/soc.py --sim   [litex_sim options]   build + run the Verilator model (litex_sim based)
  hw/soc.py --board [litex-boards options] generate the Quartus project (no Quartus run by default)

Parameters (memory map) are read from config/memmap.json.  Both entry points use the same
CPU variant, SDRAM module and framebuffer parameters:
  CPU          VexRiscv "standard" (rv32im, I$/D$)
  SDRAM        IS42S16320 (64 MiB, 16-bit SDR), main_ram at 0x40000000
  timer0       uptime enabled
  video        640x480@60 framebuffer, RGB565, base = fb_base
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MEMMAP = os.path.join(ROOT, "config", "memmap.json")

CPU_TYPE = "vexriscv"
CPU_VARIANT = "standard"
SDRAM_MODULE = "IS42S16320"
SYS_CLK_FREQ = 50e6
VIDEO_TIMINGS = "640x480@60Hz"
VIDEO_FORMAT = "rgb565"
CSR_KEYS = {  # memmap csr name -> (kind, csr.json name)
    "uart": ("base", "uart"),
    "timer0": ("base", "timer0"),
    "ctrl_scratch": ("reg", "ctrl_scratch"),
    "video_framebuffer": ("base", "video_framebuffer"),
}


def load_memmap():
    with open(MEMMAP, encoding="utf-8") as f:
        data = json.load(f)
    return {
        "main_ram_base": int(data["main_ram"]["base"], 0),
        "main_ram_size": int(data["main_ram"]["size"], 0),
        "fb_base": int(data["fb_base"], 0),
    }


def sync_memmap(csr_json_path):
    """Write csr addresses from LiteX csr.json back to config/memmap.json and regenerate memmap.h."""
    with open(csr_json_path, encoding="utf-8") as f:
        csr_json = json.load(f)
    with open(MEMMAP, encoding="utf-8") as f:
        data = json.load(f)
    csr = {}
    for key, (kind, name) in CSR_KEYS.items():
        addresses = csr_json["csr_bases"] if kind == "base" else csr_json["csr_registers"]
        if name not in addresses:
            print("[soc] csr.json lacks %s" % name, file=sys.stderr)
            continue
        addr = addresses[name]
        csr[key] = "0x%08x" % (addr if isinstance(addr, int) else addr["addr"])
    data["csr"] = csr
    with open(MEMMAP, "w", encoding="utf-8", newline="\n") as f:
        json.dump(data, f, indent=2)
        f.write("\n")
    import subprocess
    subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "gen_memmap.py")])
    print("[soc] memmap.json csr <-", csr_json_path)


# --------------------------------------------------------------------------------------------
# Simulation: the litex_sim adaptations live in sim/litex/soc_sim.py (simulation plumbing, not design)
# --------------------------------------------------------------------------------------------

def run_sim(args):
    sys.path.insert(0, os.path.join(ROOT, "sim", "litex"))
    from soc_sim import run_sim as _run_sim
    _run_sim(args)


# --------------------------------------------------------------------------------------------
# Board (Quartus project)
# --------------------------------------------------------------------------------------------

def export_board_project(output_dir, name, export_dir):
    """LiteX writes <name>.qsf/.v/.sdc/.init but no .qpf and absolute (WSL) source paths.
    Produce a self-contained, Windows-usable copy: relative paths + .qpf."""
    import re
    import shutil
    gateware_dir = os.path.join(output_dir, "gateware")
    name = "terasic_de10lite"
    os.makedirs(export_dir, exist_ok=True)
    for filename in os.listdir(gateware_dir):
        if filename.endswith((".v", ".sdc", ".init", ".qsf")):
            shutil.copy(os.path.join(gateware_dir, filename), os.path.join(export_dir, filename))
    # Third-party sources referenced by absolute path: copy next to the project.
    qsf_path = os.path.join(export_dir, name + ".qsf")
    with open(qsf_path, encoding="utf-8") as f:
        qsf = f.read()

    def fix(match):
        source_path = match.group(2)
        base_name = os.path.basename(source_path)
        if os.path.isabs(source_path) and os.path.exists(source_path):
            shutil.copy(source_path, os.path.join(export_dir, base_name))
        return match.group(1) + base_name + match.group(3)

    qsf = re.sub(r"(-name \w+_FILE )(\S+)( -library work)", fix, qsf)
    if "PROJECT_OUTPUT_DIRECTORY" not in qsf:
        qsf += "\nset_global_assignment -name PROJECT_OUTPUT_DIRECTORY output_files\n"
    if "NUM_PARALLEL_PROCESSORS" not in qsf:
        qsf += "\nset_global_assignment -name NUM_PARALLEL_PROCESSORS 4\n"
    with open(qsf_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(qsf)
    with open(os.path.join(export_dir, name + ".qpf"), "w", encoding="utf-8", newline="\n") as f:
        f.write('QUARTUS_VERSION = "18.1"\nPROJECT_REVISION = "%s"\n' % name)
    print("[soc] board project generated in", output_dir, "; self-contained copy in", export_dir)


RISCV_GCC_DIR = os.path.expanduser("~/tools/xpack-riscv-none-elf-gcc-15.2.0-1/bin")


def run_board(args):
    memmap = load_memmap()
    # The LiteX BIOS needs a RISC-V cross compiler; add the project toolchain if it is not on PATH.
    import shutil
    if not shutil.which("riscv-none-elf-gcc") and os.path.isdir(RISCV_GCC_DIR):
        os.environ["PATH"] = RISCV_GCC_DIR + os.pathsep + os.environ.get("PATH", "")
    from migen import ClockDomain, ClockSignal, Signal
    from litex.gen import LiteXModule
    from litex.build.io import DDROutput
    from litex.build.parser import LiteXArgumentParser
    from litex.soc.cores.clock import Max10PLL
    from litex.soc.cores.video import VideoVGAPHY
    from litex.soc.integration.soc_core import SoCCore
    from litex.soc.integration.builder import Builder
    from litedram.modules import IS42S16320
    from litedram.phy import GENSDRPHY
    from litex_boards.platforms import terasic_de10lite

    class NamedMax10PLL(Max10PLL):
        """Max10PLL whose ALTPLL instance gets a fixed name (SDC and hw/quartus_report.tcl refer to it)."""
        def __init__(self, inst_name, **soc_kwargs):
            Max10PLL.__init__(self, **soc_kwargs)
            self.inst_name = inst_name

        def do_finalize(self):
            before = set(self._fragment.specials)
            Max10PLL.do_finalize(self)
            altpll_instances = [special for special in self._fragment.specials if special not in before and getattr(special, "of", None) == "ALTPLL"]
            assert len(altpll_instances) == 1, "expected exactly one ALTPLL instance"
            altpll_instances[0].name_override = self.inst_name

    class ClockResetGenerator(LiteXModule):
        def __init__(self, platform, sys_clk_freq, sdram_clk_phase, vga_clk_freq):
            self.rst = Signal()
            self.cd_sys = ClockDomain()
            self.cd_sys_ps = ClockDomain()
            self.cd_vga = ClockDomain()
            clk50 = platform.request("clk50")
            # PLL "sys_pll": sys + SDRAM clock, exactly 50 MHz (margin=0).  The VCO values LiteX prints are
            # nominal (ALTPLL takes only the M/C ratio); Quartus chooses its own VCO: 600 MHz, K=2.
            self.pll = pll = NamedMax10PLL("sys_pll", speedgrade="-7")
            self.comb += pll.reset.eq(self.rst)
            pll.register_clkin(clk50, 50e6)
            pll.create_clkout(self.cd_sys, sys_clk_freq, margin=0)
            pll.create_clkout(self.cd_sys_ps, sys_clk_freq, phase=sdram_clk_phase, margin=0)
            # PLL "vga_pll": VGA pixel clock.  Sharing one PLL forced a common VCO and the solver settled for
            # sys=50.2 MHz / vga=25.1 MHz (1 % margin).  A separate PLL gives sys exactly 50 MHz and
            # vga = 25.2 MHz (ratio 63/125; Quartus picks VCO 630 MHz, PFD 10 MHz): 0.1 % above the nominal
            # 25.175 MHz, i.e. an exact 60.00 Hz frame rate for the 800x525 total.
            self.vga_pll = vga_pll = NamedMax10PLL("vga_pll", speedgrade="-7")
            self.comb += vga_pll.reset.eq(self.rst)
            vga_pll.register_clkin(clk50, 50e6)
            vga_pll.create_clkout(self.cd_vga, vga_clk_freq, margin=1.5e-3)
            # Same as litex-boards: the SoC reset only drives the PLL reset synchronizers (async).
            platform.toolchain.additional_sdc_commands.append(
                "set_false_path -from [get_clocks {*sys_pll|*clk[0]}] -to [get_clocks {clk50}]")
            # sys (50 MHz) and vga (25.2 MHz) are unrelated: the only crossings are the framebuffer
            # async FIFO (gray-code pointers + MultiReg) and the video timing CSR registers.
            platform.toolchain.additional_sdc_commands.append(
                "set_clock_groups -asynchronous -group {*vga_pll|*clk[0]} "
                "-group {clk50 *sys_pll|*clk[0] *sys_pll|*clk[1]}")
            # PLL clocks carry no uncertainty by default in the LiteX SDC (Quartus critical warning 332168).
            platform.toolchain.additional_sdc_commands.append("derive_clock_uncertainty")
            # SDRAM I/O timing (not in the LiteX SDC, so the sys_ps phase was never checked).
            # IS42S16320 -7, CL3: read tAC max 5.4 ns / tOH min 2.7 ns; write/command tIS 1.5 ns / tIH 0.8 ns.
            platform.toolchain.additional_sdc_commands += [
                "create_generated_clock -name sdram_clk_pin -source [get_pins {sys_pll|auto_generated|pll1|clk[1]}] "
                "[get_ports {sdram_clock}]",
                "set_input_delay  -clock sdram_clk_pin -max 5.4  [get_ports {sdram_dq*}]",
                "set_input_delay  -clock sdram_clk_pin -min 2.7  [get_ports {sdram_dq*}]",
                "set_output_delay -clock sdram_clk_pin -max 1.5  [get_ports {sdram_a* sdram_ba* sdram_cs_n sdram_cke "
                "sdram_ras_n sdram_cas_n sdram_we_n sdram_dm* sdram_dq*}]",
                "set_output_delay -clock sdram_clk_pin -min -0.8 [get_ports {sdram_a* sdram_ba* sdram_cs_n sdram_cke "
                "sdram_ras_n sdram_cas_n sdram_we_n sdram_dm* sdram_dq*}]",
            ]
            # Pack the SDRAM pad registers into the I/O cells (shorter, fixed pad delay).
            platform.toolchain.additional_qsf_commands += [
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_dq[*]",
                "set_instance_assignment -name FAST_OUTPUT_ENABLE_REGISTER ON -to sdram_dq[*]",
                "set_instance_assignment -name FAST_INPUT_REGISTER ON -to sdram_dq[*]",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_a[*]",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_ba[*]",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_dm[*]",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_cs_n",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_cke",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_ras_n",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_cas_n",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to sdram_we_n",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to vga_r[*]",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to vga_g[*]",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to vga_b[*]",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to vga_hsync_n",
                "set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to vga_vsync_n",
            ]
            # VGA pins: registered in the vga domain, constrained relative to the pixel clock (no external
            # setup/hold requirement; a monitor has none), so that no port is left unconstrained.
            # UART pins are asynchronous (115200 baud, 2-FF synchronised in RTL): false paths.
            platform.toolchain.additional_sdc_commands += [
                "set_output_delay -clock [get_clocks {*vga_pll|*clk[0]}] -max 0 [get_ports {vga_*}]",
                "set_output_delay -clock [get_clocks {*vga_pll|*clk[0]}] -min 0 [get_ports {vga_*}]",
                "set_false_path -from [get_ports {serial_rx}]",
                "set_false_path -to [get_ports {serial_tx}]",
            ]
            self.specials += DDROutput(1, 0, platform.request("sdram_clock"), ClockSignal("sys_ps"))

    class DoomSoC(SoCCore):
        def __init__(self, sys_clk_freq=SYS_CLK_FREQ, sdram_clk_phase=90,
                     vga_clk_freq=25.2e6, fb_fifo_depth=64 * 1024, **kwargs):
            platform = terasic_de10lite.Platform()
            self.crg = ClockResetGenerator(platform, sys_clk_freq, sdram_clk_phase, vga_clk_freq)
            kwargs.setdefault("cpu_type", CPU_TYPE)
            kwargs.setdefault("cpu_variant", CPU_VARIANT)
            SoCCore.__init__(self, platform, sys_clk_freq, ident="DE10-Lite DOOM SoC", **kwargs)
            assert self.mem_map["main_ram"] == memmap["main_ram_base"]
            self.sdrphy = GENSDRPHY(platform.request("sdram"), sys_clk_freq)
            self.add_sdram("sdram", phy=self.sdrphy, module=IS42S16320(sys_clk_freq, "1:1"),
                           l2_cache_size=kwargs.get("l2_size", 8192))
            assert self.bus.regions["main_ram"].size == memmap["main_ram_size"], "main_ram size mismatch"
            self.videophy = VideoVGAPHY(platform.request("vga"), clock_domain="vga")
            self.add_video_framebuffer(phy=self.videophy, timings=VIDEO_TIMINGS, clock_domain="vga",
                                       format=VIDEO_FORMAT, base=memmap["fb_base"], fifo_depth=fb_fifo_depth)

    parser = LiteXArgumentParser(platform=terasic_de10lite.Platform,
                                 description="DE10-Lite DOOM SoC (board)")
    parser.add_target_argument("--sys-clk-freq", default=SYS_CLK_FREQ, type=float)
    parser.add_target_argument("--sdram-clk-phase", default=90, type=float)
    parser.add_target_argument("--fb-fifo-depth", default=64 * 1024, type=int,
                               help="Framebuffer FIFO depth in bytes.")
    parser.add_target_argument("--export-dir", default=os.path.join(ROOT, "build", "l4", "gateware"),
                               help="Copy a self-contained Quartus project (relative paths, .qpf) here.")
    parser.add_target_argument("--compile", action="store_true",
                               help="Run Quartus (default: generate project only).")
    parser.set_defaults(timer_uptime=True, build=True)
    options = parser.parse_args(args)
    soc_kwargs = parser.soc_argdict
    soc_kwargs["timer_uptime"] = True
    soc = DoomSoC(sys_clk_freq=options.sys_clk_freq, sdram_clk_phase=options.sdram_clk_phase,
                  fb_fifo_depth=options.fb_fifo_depth, **soc_kwargs)
    builder_kwargs = parser.builder_argdict
    if not options.compile:
        builder_kwargs["compile_gateware"] = False
    builder = Builder(soc, **builder_kwargs)
    toolchain_kwargs = parser.toolchain_argdict
    if not options.compile:
        toolchain_kwargs["run"] = False
    builder.build(**toolchain_kwargs)
    export_board_project(builder.output_dir, soc.platform.name if hasattr(soc.platform, "name") else "terasic_de10lite",
                         options.export_dir)


def main():
    argv = sys.argv[1:]
    if not argv or argv[0] not in ("--sim", "--board", "--sync-memmap"):
        print(__doc__)
        return 2
    mode, rest = argv[0], argv[1:]
    if mode == "--sim":
        run_sim(rest)
    elif mode == "--board":
        run_board(rest)
    else:
        sync_memmap(rest[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
