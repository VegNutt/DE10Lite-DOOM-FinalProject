#!/usr/bin/env python3
"""L3 simulation entry: the DE10-Lite DOOM SoC on litex_sim (Verilator).

Called through `hw/soc.py --sim` (sim/litex/run_sim.sh, soc_l3.py).  This file only adapts litex_sim so that the
simulated SoC matches the board SoC in hw/soc.py (CPU, SDRAM, framebuffer parameters come from hw/soc.py and
config/memmap.json).  Teammates: read hw/soc.py for the design; this file is simulation plumbing.
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "hw"))

from soc import (CPU_TYPE, CPU_VARIANT, SDRAM_MODULE, SYS_CLK_FREQ, VIDEO_FORMAT,  # noqa: E402
                 load_memmap, sync_memmap)


def run_sim(args):
    memmap = load_memmap()
    sim_clk = SYS_CLK_FREQ
    out_dir = None
    passthrough_args = []
    remaining_args = iter(args)
    for a in remaining_args:
        if a == "--sim-clk-freq":
            sim_clk = float(next(remaining_args))
        elif a == "--ram-init":  # litex_sim forbids --ram-init with SDRAM: map to --sdram-init
            passthrough_args += ["--sdram-init", next(remaining_args)]
        else:
            passthrough_args.append(a)
    if "--output-dir" in passthrough_args:
        out_dir = passthrough_args[passthrough_args.index("--output-dir") + 1]

    import litex.tools.litex_sim as litex_sim
    from types import SimpleNamespace

    # 1) sys_clk_freq: litex_sim hard-codes 1 MHz; use the real 50 MHz so that SDRAM/timer/uptime
    #    and DOOM timing match the board.
    orig_core = litex_sim.SoCCore

    def core_init(self, platform, clk_freq=None, **kw):
        return orig_core.__init__(self, platform, clk_freq=int(sim_clk), **kw)

    litex_sim.SoCCore = SimpleNamespace(__init__=core_init)

    orig_clocker = litex_sim.SimConfig.add_clocker

    def add_clocker(self, name, freq_hz=None, **kw):
        return orig_clocker(self, name, freq_hz=int(sim_clk), **kw)

    litex_sim.SimConfig.add_clocker = add_clocker

    orig_add_module = litex_sim.SimConfig.add_module

    def add_module(self, name, *a, **kw):
        if name == "sim_perf" and kw.get("args"):
            kw["args"]["freq_hz"] = int(sim_clk)
        return orig_add_module(self, name, *a, **kw)

    litex_sim.SimConfig.add_module = add_module

    # 2) Framebuffer: RGB565 at fb_base (litex_sim default is rgb888 at the end of main RAM).
    orig_fb = litex_sim.SimSoC.add_video_framebuffer

    def add_fb(self, **kw):
        kw.update(format=VIDEO_FORMAT, base=memmap["fb_base"])
        return orig_fb(self, **kw)

    litex_sim.SimSoC.add_video_framebuffer = add_fb

    # 3) After generation, write csr addresses back to memmap.json (once per build).
    orig_build = litex_sim.Builder.build

    def build(self, *a, **kw):
        user_callback = kw.get("pre_run_callback")

        def pre_run(vns):
            for csr_json_path in (os.path.join(self.generated_dir, "csr.json"),
                         os.path.join(self.output_dir, "csr.json")):
                if os.path.exists(csr_json_path):
                    sync_memmap(csr_json_path)
                    break
            else:
                print("[soc] WARNING: csr.json not found for memmap sync")
            if user_callback:
                user_callback(vns)

        kw["pre_run_callback"] = pre_run
        return orig_build(self, *a, **kw)

    litex_sim.Builder.build = build

    defaults = [
        "--cpu-type", CPU_TYPE, "--cpu-variant", CPU_VARIANT,
        "--with-sdram", "--sdram-module", SDRAM_MODULE, "--sdram-data-width", "16",
        "--timer-uptime", "--with-video-framebuffer", "--video-vsync",
    ]
    # Options given on the command line override defaults of the same name.
    given = {a for a in passthrough_args if a.startswith("--")}
    default_args = []
    i = 0
    while i < len(defaults):
        option = defaults[i]
        values = []
        j = i + 1
        while j < len(defaults) and not defaults[j].startswith("--"):
            values.append(defaults[j])
            j += 1
        if option not in given:
            default_args += [option] + values
        i = j
    sys.argv = [sys.argv[0]] + default_args + passthrough_args
    print("[soc] litex_sim args:", " ".join(sys.argv[1:]), " sys_clk=%d" % sim_clk)
    litex_sim.main()

