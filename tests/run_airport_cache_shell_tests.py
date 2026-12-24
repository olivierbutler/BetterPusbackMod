#!/usr/bin/env python3
"""Dry-run the production cache shell callbacks, with a fake worker/SDK."""
import os
from pathlib import Path
import subprocess
import tempfile
from airport_cache_source import function

repo = Path(__file__).resolve().parents[1]
src = (repo / "src/xplane.c").read_text()
start = src.index("typedef struct {\n    XPLMCommandRef *command;")
end = src.index("static cache_command_t cache_commands[]", start)
core_start = src.index("static struct {\n    XPLMCommandRef command;")
core_end = src.index("void\nbp_cache_register_command(", core_start)
commands = src[src.index("static cache_command_t cache_commands[]"):src.index(
    "static int\ncache_command_dispatch")]
# All operational and shell commands must be mediated by the same wrapper.
assert commands.count("{ &") == 20
assert commands.count("B_TRUE, B_FALSE") == 2
assert "XPLMRegisterCommandHandler(*entry->command," in function(src, "cache_command_handlers")
assert function(src, "bp_priv_disable").index("cache_ready_value = 0") < \
    function(src, "bp_priv_disable").index("bp_airport_cache_destroy")
assert "XPLMRegisterFlightLoopCallback(status_check" in function(src, "bp_priv_activate")
assert "XPLMRegisterFlightLoopCallback(status_check" not in function(src, "bp_priv_enable")

with tempfile.TemporaryDirectory(prefix="bpb-cache-shell-") as directory:
    work = Path(directory)
    (work / "airport_cache_shell.inc").write_text(src[start:end] +
        src[core_start:core_end] + "\n".join(
        function(src, name) for name in ("cache_command_dispatch", "bp_cache_register_command",
            "bp_cache_unregister_command", "cache_slave_write",
            "cache_operation_write", "cache_retire_active", "cache_finish_retirement",
            "airport_cache_poll")))
    binary = work / "cache-shell-test"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror",
        f"-I{work}", f"-I{repo / 'src'}", str(repo / "tests/airport_cache_shell_test.c"),
        "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
