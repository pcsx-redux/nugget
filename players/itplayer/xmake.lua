local root = path.join(os.scriptdir(), "../..")
local mips = path.join(os.scriptdir(), "../..")

set_allowedmodes("debug", "dev", "release")
includes(mips)

target("nugget.itplayer", function()
    set_kind("static")
    add_rules("nugget")
    add_files("itplayer.c")
end)

target("itplayer.song", function ()
    set_kind("static")
    add_rules("nugget", "nugget.bin2c")
    add_values("nugget.bin2c.files", "song.psit", "song.smp")
end)

target("itplayer.demo", function()
    set_kind("binary")
    add_rules("nugget")
    add_deps("nugget.itplayer", "itplayer.song")
    add_files("demo.c")
end)

target("itplayer.demo.ps-exe", function()
    add_deps("itplayer.demo")
    add_rules("ps-exe")
end)
