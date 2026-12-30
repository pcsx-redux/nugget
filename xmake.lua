local root = path.join(os.scriptdir())
local mips = path.join(os.scriptdir())

includes(path.join(root, "tools", "xmake", "assets.lua"))

local xmakePsx = path.join(root, "third_party", "xmake-psx")
if not os.isfile(path.join(xmakePsx, "xmake.lua")) then
    print("nugget: %s is empty, so the psx rule cannot load. Fetch the submodules: git submodule sync --recursive && git submodule update --init --recursive", xmakePsx)
end
includes(xmakePsx)

-- Turns the one binary target this depends on into a PS-X EXE, the same
-- layout the Makefile build produces through ps-exe.ld: the file holds the
-- loadable segments' file contents only, and crt0 clears BSS.
rule("ps-exe", function()
    on_load(function(target)
        target:set("kind", "binary")
        target:set("plat", "psx")
        target:set("arch", "mipsel")
        if not target:get("extension") then
            target:set("extension", ".ps-exe")
        end
    end)
    before_config(function(target)
        local binary
        for _, dep in ipairs(target:orderdeps()) do
            if dep:kind() == "binary" then
                if binary then
                    raise("nugget: ps-exe target %s depends on more than one binary", target:name())
                end
                binary = dep
            end
        end
        if not binary then
            raise("nugget: ps-exe target %s needs a binary dependency", target:name())
        end
        target:data_set("nugget.ps-exe.binary", binary)
        target:set("basename", binary:basename())
    end)
    on_build(function(target)
        import("core.project.depend")
        local binary = target:data("nugget.ps-exe.binary")
        local input = binary:targetfile()
        local output = target:targetfile()
        local spvalue = target:values("ps-exe.sp")
        depend.on_changed(function()
            local elf = io.readfile(input, {encoding = "binary"})
            local function u16(offset) return string.unpack("<I2", elf, offset + 1) end
            local function u32(offset) return string.unpack("<I4", elf, offset + 1) end
            if elf:sub(1, 4) ~= "\x7fELF" or elf:byte(5) ~= 1 or elf:byte(6) ~= 1 then
                raise("nugget: %s is not a little-endian ELF32 file", input)
            end
            local entry = u32(0x18)
            local phoff, phentsize, phnum = u32(0x1c), u16(0x2a), u16(0x2c)
            local segments = {}
            local low, high
            for i = 0, phnum - 1 do
                local ph = phoff + i * phentsize
                local vaddr, filesz = u32(ph + 8), u32(ph + 16)
                -- PT_LOAD, skipping the scratchpad, which the loader cannot fill.
                if u32(ph) == 1 and filesz > 0 and vaddr ~= 0x1f800000 then
                    local offset = u32(ph + 4)
                    table.insert(segments, {vaddr = vaddr, data = elf:sub(offset + 1, offset + filesz)})
                    low = low and math.min(low, vaddr) or vaddr
                    high = high and math.max(high, vaddr + filesz) or vaddr + filesz
                end
            end
            if not low then
                raise("nugget: %s has nothing to load", input)
            end
            local size = (high - low + 0x7ff) & ~0x7ff
            -- The info block at 0x780, the same one ps-exe.ld writes; see doc/psexe-header.md.
            local shoff, shentsize, shnum, shstrndx = u32(0x20), u16(0x2e), u16(0x30), u16(0x32)
            local function shdr(i)
                local sh = shoff + i * shentsize
                return {name = u32(sh), type = u32(sh + 4), offset = u32(sh + 16), size = u32(sh + 20), link = u32(sh + 24)}
            end
            local shstr = shnum > 0 and shdr(shstrndx)
            local tag = ""
            local symbols = {}
            for i = 0, shnum - 1 do
                local sh = shdr(i)
                -- SHT_NOBITS has no bytes in the file.
                if sh.type ~= 8 and string.unpack("z", elf, shstr.offset + sh.name + 1) == ".psexe.tag" then
                    tag = elf:sub(sh.offset + 1, sh.offset + sh.size)
                elseif sh.type == 2 then
                    -- SHT_SYMTAB: 16-byte entries, names in the linked string table.
                    local strtab = shdr(sh.link).offset
                    for entry = sh.offset, sh.offset + sh.size - 16, 16 do
                        local name = string.unpack("z", elf, strtab + u32(entry) + 1)
                        if name == "__heap_start" or name == "__stack_start" or name == "__stack_reserve"
                            or name == "_sp" or name == "__sp" then
                            symbols[name] = u32(entry + 4)
                        end
                    end
                end
            end
            if not symbols.__heap_start or not symbols.__stack_start then
                raise("nugget: %s has no __heap_start or __stack_start symbol", input)
            end
            if #tag > 96 then
                raise("nugget: %s has a .psexe.tag of %d bytes, more than 96", input, #tag)
            end
            local reserve = symbols.__stack_reserve or 0
            -- Like ps-exe.ld: _sp when the program defines it, else what the script makes of RAM_SIZE.
            local sp = spvalue or symbols._sp or symbols.__sp or 0x801fff00
            local info = "NGTB" .. string.pack("<I2I2I4I4I4", 1, 128, symbols.__heap_start,
                (symbols.__stack_start - reserve) & 0xffffffff, reserve)
                .. string.rep("\0", 12) .. tag .. string.rep("\0", 96 - #tag)
            local image = {}
            local cursor = low
            table.sort(segments, function(a, b) return a.vaddr < b.vaddr end)
            for _, segment in ipairs(segments) do
                table.insert(image, string.rep("\0", segment.vaddr - cursor))
                table.insert(image, segment.data)
                cursor = segment.vaddr + #segment.data
            end
            table.insert(image, string.rep("\0", low + size - cursor))
            local header = "PS-X EXE" .. string.rep("\0", 8)
                .. string.pack("<I4I4I4I4", entry, 0, low, size)
                .. string.rep("\0", 16)
                .. string.pack("<I4I4", sp, 0)
            header = header .. string.rep("\0", 0x780 - #header) .. info
            os.mkdir(path.directory(output))
            io.writefile(output, header .. table.concat(image), {encoding = "binary"})
            print("ps-exe %s", output)
        end, {files = input, values = {tostring(spvalue)}})
    end)
end)

target("nugget.crt", function()
    set_kind("static")
    add_rules("psx")
    add_files(path.join(mips, "common", "crt0", "memory-c.c"))
    add_files(path.join(mips, "common", "crt0", "memory-s.s"))
    add_files(path.join(mips, "common", "syscalls", "printf.s"))
    add_values("psx.no_gpopt", true)
    add_values("psx.abi", "o32")
    add_asflags("-mabi=32")
    add_cxflags("-mabi=32", "-fno-reg-struct-return", "-G0")
    add_cxflags("-fno-fuse-ops-with-volatile-access")
end)

rule("nugget", function()
    add_deps("psx")
    on_load(function(target)
        target:add("includedirs", mips)
        target:add("values", "psx.no_crt", true)
        target:add("values", "psx.no_ldscript", true)
        target:add("values", "psx.no_gpopt", true)
        -- o32, like the BIOS and the Makefile build. xmake-psx's default eabi
        -- also passes -fcall-saved-k0/k1, which -mabi=32 below does not undo,
        -- and the exception handler clobbers k0 and k1.
        target:set("values", "psx.abi", "o32")
        target:add("asflags", "-mabi=32")
        target:add("cxflags", "-mabi=32", "-fno-reg-struct-return", "-G0", "-fno-strict-aliasing")
        -- gcc 16 can narrow a 32-bit volatile hardware register load; xmake
        -- checks these and drops them on compilers that lack the option.
        target:add("cxflags", "-fno-fuse-ops-with-volatile-access")
        target:add("ldflags", "-fno-fuse-ops-with-volatile-access")
        -- The ps-exe rule reads the symbols, and the stock release modes strip
        -- them unless something else is already set.
        if not target:get("strip") then
            target:set("strip", "none")
        end
    end)
    before_config(function(target)
        if target:get("kind") == "binary" then
            target:add("deps", "nugget.crt")
            -- C++ needs the startup code that runs constructors. The "c++" value
            -- decides when it is set, else the sources do.
            local cxx = target:values("c++")
            if cxx == nil then
                for _, file in ipairs(target:sourcefiles()) do
                    local ext = path.extension(file)
                    cxx = cxx or ext == ".cpp" or ext == ".cc" or ext == ".cxx"
                end
            end
            if cxx then
                target:add("files", path.join(mips, "common", "crt0", "crt0cxx.s"))
                target:add("files", path.join(mips, "common", "crt0", "cxxglue.c"))
            else
                target:add("files", path.join(mips, "common", "crt0", "crt0.s"))
            end
            target:add("files", path.join(mips, "xmake.ld"))
            target:add("files", path.join(mips, "nooverlay.ld"))
        end
    end)
end)
