"""What the documentation site shows, in this order. generate.py fails on a public header that is not here."""

# The guides: (title, page, file in the repository).
GUIDES = [
    ('Getting started', 'getting-started.md', 'psyqo/GETTING_STARTED.md'),
    ('Concepts', 'concepts.md', 'psyqo/CONCEPTS.md'),
    ('Lua', 'lua.md', 'psyqo-lua/README.md'),
    ('Archives and paths', 'paths.md', 'psyqo-paths/README.md'),
    ('The PS-X EXE header block', 'psexe-header.md', 'doc/psexe-header.md'),
]

# The reference, one page per header: section -> (title, header).
REFERENCE = {
    'A program and its frames': [
        ('Application', 'psyqo/application.hh'),
        ('Scene', 'psyqo/scene.hh'),
        ('GPU', 'psyqo/gpu.hh'),
        ('Kernel', 'psyqo/kernel.hh'),
        ('TaskQueue', 'psyqo/task.hh'),
        ('Coroutine', 'psyqo/coroutine.hh'),
        ('SuspendedCoroutine', 'psyqo/suspended-coroutine.hh'),
    ],
    'Drawing': [
        ('Colors, vertices, pages', 'psyqo/primitives/common.hh'),
        ('Triangles', 'psyqo/primitives/triangles.hh'),
        ('Quads', 'psyqo/primitives/quads.hh'),
        ('Rectangles', 'psyqo/primitives/rectangles.hh'),
        ('Sprites', 'psyqo/primitives/sprites.hh'),
        ('Lines', 'psyqo/primitives/lines.hh'),
        ('Drawing settings', 'psyqo/primitives/control.hh'),
        ('Fills and the cache', 'psyqo/primitives/misc.hh'),
        ('Fragments', 'psyqo/fragments.hh'),
        ('OrderingTable', 'psyqo/ordering-table.hh'),
        ('Font', 'psyqo/font.hh'),
        ('TIM', 'psyqo/tim.hh'),
        ('Subdivision', 'psyqo/subdivision.hh'),
        ('The Primitive concept', 'psyqo/primitive-concept.hh'),
        ('The Fragment concept', 'psyqo/fragment-concept.hh'),
    ],
    'Math': [
        ('FixedPoint', 'psyqo/fixed-point.hh'),
        ('Vector', 'psyqo/vector.hh'),
        ('Matrix33', 'psyqo/matrix.hh'),
        ('Trig', 'psyqo/trigonometry.hh'),
        ('atan2', 'psyqo/atan2.hh'),
        ('SoftMath', 'psyqo/soft-math.hh'),
        ('GteMath', 'psyqo/gte-math.hh'),
        ('GTE commands', 'psyqo/gte-kernels.hh'),
        ('GTE registers', 'psyqo/gte-registers.hh'),
        ('Bezier', 'psyqo/bezier.hh'),
    ],
    'Sound': [
        ('SPU', 'psyqo/spu.hh'),
    ],
    'Controllers and memory cards': [
        ('SimplePad', 'psyqo/simplepad.hh'),
        ('AdvancedPad', 'psyqo/advancedpad.hh'),
        ('HelixSelector', 'psyqo/helix-selector.hh'),
        ('MemoryCard', 'psyqo/memory-card.hh'),
        ('MemoryCardFileSystem', 'psyqo/memory-card-filesystem.hh'),
        ('SIO0Bus', 'psyqo/sio0-bus.hh'),
    ],
    'Disc and files': [
        ('CDRom', 'psyqo/cdrom.hh'),
        ('CDRomDevice', 'psyqo/cdrom-device.hh'),
        ('CDRomPCDrv', 'psyqo/cdrom-pcdrv.hh'),
        ('Commands to the drive', 'psyqo/cdrom-commandbuffer.hh'),
        ('ISO9660Parser', 'psyqo/iso9660-parser.hh'),
        ('MSF', 'psyqo/msf.hh'),
        ('CDRomLoader', 'psyqo-paths/cdrom-loader.hh'),
        ('ArchiveManager', 'psyqo-paths/archive-manager.hh'),
        ('StrPlayer', 'psyqo-paths/str-player.hh'),
    ],
    'Memory and strings': [
        ('Buffer', 'psyqo/buffer.hh'),
        ('BumpAllocator', 'psyqo/bump-allocator.hh'),
        ('String helpers', 'psyqo/strings-helpers.hh'),
        ('Formatted text', 'psyqo/xprintf.h'),
        ('adler32', 'psyqo/adler32.hh'),
    ],
    'Debugging': [
        ('Profiler', 'psyqo/profiler.hh'),
        ('ShadowStack', 'psyqo/shadow-stack.hh'),
        ('Monitor', 'psyqo/monitor.hh'),
        ('HostLink', 'psyqo/host-link.hh'),
    ],
    'Lua': [
        ('Lua', 'psyqo-lua/lua.hh'),
    ],
    'The hardware registers': [
        ('Register', 'psyqo/hardware/hwregs.hh'),
        ('CPU', 'psyqo/hardware/cpu.hh'),
        ('GPU ports', 'psyqo/hardware/gpu.hh'),
        ('CD-ROM', 'psyqo/hardware/cdrom.hh'),
        ('Bus settings', 'psyqo/hardware/sbus.hh'),
        ('Serial ports', 'psyqo/hardware/sio.hh'),
    ],
    'Beside psyqo': [
        ('modplayer', 'modplayer/modplayer.h'),
        ('xmplayer', 'players/xmplayer/xmplayer.h'),
        ('itplayer', 'players/itplayer/itplayer.h'),
        ('psmplayer', 'players/psmplayer/psmplayer.h'),
        ('spdplayer', 'players/spdplayer/spdplayer.h'),
        ('gpdplayer', 'players/gpdplayer/gpdplayer.h'),
        ('bsdec', 'bsdec/bsdec.h'),
        ('PCDRV', 'common/kernel/pcdrv.h'),
        ('Meshes', 'common/util/psxm.hh'),
        ('BitField', 'common/util/bitfield.hh'),
        ('MIPS encoder', 'common/util/encoder.hh'),
        ('MIPS decoder', 'common/util/decoder.hh'),
    ],
}

# Headers whose content goes to the page of another one.
PART_OF = {
    'common/util/buffer.hh': 'psyqo/buffer.hh',
    'common/libc/xprintf.h': 'psyqo/xprintf.h',
    'psyqo/internal/gpu/configuration.hh': 'psyqo/gpu.hh',
}

# Headers of the folders above without a page of their own: they only include others, or are not for programs.
WITHOUT_PAGE = [
    'psyqo/primitives.hh',
    'psyqo/shared.hh',
    'psyqo/alloc.h',
    'psyqo/utility-polyfill.h',
    'bsdec/bsdec-vlc.h',
    'common/util/djbhash.h',
    'common/util/mips.hh',
    'common/util/sjis-decode.hh',
    'common/util/sjis-encode-table.h',
    'common/util/sjis-encode.hh',
    'common/util/sjis-fullwidth-ascii.hh',
    'common/util/sjis-table.h',
    'common/util/sjis-title-encoder.hh',
    'common/util/utf8-decode.hh',
    'common/util/util.h',
]

# Where every header needs a place in one of the lists.
FOLDERS = ['psyqo', 'psyqo/primitives', 'psyqo/hardware', 'psyqo-lua', 'psyqo-paths', 'common/util', 'modplayer', 'bsdec']
FOLDERS += ['players/' + name for name in ('xmplayer', 'itplayer', 'psmplayer', 'spdplayer', 'gpdplayer')]
