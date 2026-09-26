# Copyright 2026 Google LLC
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met: redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer;
# redistributions in binary form must reproduce the above copyright
# notice, this list of conditions and the following disclaimer in the
# documentation and/or other materials provided with the distribution;
# neither the name of the copyright holders nor the names of its
# contributors may be used to endorse or promote products derived from
# this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
# A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
# OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
# LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

"""Tests of instruction injection into the O3 CPU. The scripts exit with a
non-zero status when a check fails."""

from testlib import *

for isa in ("riscv", "x86", "arm"):
    gem5_verify_config(
        name=f"o3_injection_semantics_{isa}",
        verifiers=(),
        config=joinpath(getcwd(), "semantics.py"),
        config_args=["--isa", isa],
        valid_isas=(constants.all_compiled_tag,),
        length=constants.quick_tag,
    )

    gem5_verify_config(
        name=f"o3_injection_running_program_{isa}",
        verifiers=(),
        config=joinpath(getcwd(), "running_program.py"),
        config_args=["--isa", isa],
        valid_isas=(constants.all_compiled_tag,),
        length=constants.quick_tag,
    )

    gem5_verify_config(
        name=f"o3_injection_timing_{isa}",
        verifiers=(),
        config=joinpath(getcwd(), "timing.py"),
        config_args=["--isa", isa],
        valid_isas=(constants.all_compiled_tag,),
        length=constants.quick_tag,
    )

    # Fuzz the backend with a few programs on each CPU configuration. Each
    # run takes seconds; the weekly runs cover many more programs. Random
    # squashes restart instructions that are stuck, so a run without them
    # checks that nothing gets stuck.
    gem5_verify_config(
        name=f"o3_injection_fuzz_{isa}_no_squashes",
        verifiers=(),
        config=joinpath(getcwd(), "fuzz.py"),
        config_args=[
            "--isa",
            isa,
            "--profile",
            "small",
            "--seed",
            "0",
            "--squash-interval",
            "0",
        ],
        valid_isas=(constants.all_compiled_tag,),
        length=constants.quick_tag,
    )
    for profile in ("default", "small", "split_iq", "ports"):
        gem5_verify_config(
            name=f"o3_injection_fuzz_{isa}_{profile}",
            verifiers=(),
            config=joinpath(getcwd(), "fuzz.py"),
            config_args=["--isa", isa, "--profile", profile, "--seed", "0"],
            valid_isas=(constants.all_compiled_tag,),
            length=constants.quick_tag,
        )
        gem5_verify_config(
            name=f"o3_injection_fuzz_{isa}_{profile}_long",
            verifiers=(),
            config=joinpath(getcwd(), "fuzz.py"),
            config_args=[
                "--isa",
                isa,
                "--profile",
                profile,
                "--seed",
                "1",
                "--programs",
                "500",
            ],
            valid_isas=(constants.all_compiled_tag,),
            length=constants.long_tag,
        )
