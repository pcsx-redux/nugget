-- Copied next to the sources as xmake.lua by check.sh, which sets NUGGET.
includes(os.getenv("NUGGET"))

-- The first line of the projects `xmake create` writes strips what release
-- mode links. Its rules can come before or after the ones here.
local function program(name, first, second)
    target(name, function()
        set_kind("binary")
        add_rules(first, second)
        add_files("main.cpp")
        add_ldflags("-Wl,--defsym=RAM_SIZE=8M", {force = true})
    end)
    target(name .. ".ps-exe", function()
        add_deps(name)
        add_rules("ps-exe")
    end)
end

program("before", "mode.release", "nugget")
program("after", "nugget", "mode.release")

target("plain", function()
    set_kind("binary")
    add_rules("nugget", "nugget.psxm")
    add_files("other.c")
    add_values("nugget.psxm.files", "triangle.obj")
end)

-- A bit less than 96 KB of RAM left: enough for the first stack, not for the second.
for name, reserve in pairs({fits = "0x10000", toobig = "0x20000"}) do
    target(name, function()
        set_kind("binary")
        set_default(false)
        add_rules("nugget")
        add_defines("BIG=0x1d8000")
        add_files("main.cpp")
        add_ldflags("-Wl,--defsym=__stack_reserve=" .. reserve, {force = true})
    end)
end
