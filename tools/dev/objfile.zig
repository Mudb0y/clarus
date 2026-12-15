//! What the checks of Clarus's libraries and packages read from an object file, in place of nm,
//! readelf and objdump: of an ELF file, its machine, its dynamic section (NEEDED, SONAME, RPATH,
//! RUNPATH), its program interpreter, its dynamic symbols with their version nodes and the
//! versions it needs of other libraries (GLIBC_2.34, GLIBC_PRIVATE); of a PE image, its machine,
//! the names of its export table, the DLLs it imports from and its version resource
//! (VS_VERSION_INFO).
//!
//! Every function takes the whole file as bytes and checks every offset it follows against them:
//! a file that is cut short or whose tables point outside it is `error.Malformed`, never a crash.
//! What is returned points into those bytes or is allocated with the allocator given, which is
//! meant to be an arena.
//!
//!     const bytes = try Io.Dir.cwd().readFileAlloc(io, "libclarus.so.1", arena, .unlimited);
//!     const lib = try objfile.Elf.parse(arena, bytes);
//!     for (lib.symbols) |sym| if (sym.isDefined()) ...

const std = @import("std");
const elf = std.elf;
const coff = std.coff;
const mem = std.mem;
const Allocator = mem.Allocator;
const Io = std.Io;

pub const Error = error{
    /// The file does not begin as an ELF file does.
    NotElf,
    /// The file has no "MZ" at its start.
    NoMz,
    /// The file has an "MZ" header but no PE signature where it points.
    NoPeSignature,
    /// A header, table or string lies outside the file or contradicts itself.
    Malformed,
    OutOfMemory,
};

/// Which kind of object file `bytes` is, by its first bytes.
pub const Kind = enum { elf, pe, other };

pub fn kindOf(bytes: []const u8) Kind {
    if (mem.startsWith(u8, bytes, elf.MAGIC)) return .elf;
    if (mem.startsWith(u8, bytes, "MZ")) return .pe;
    return .other;
}

/// Defined external symbols of a thin, little-endian 64-bit Mach-O dylib. Both
/// supported Darwin architectures prefix a C symbol with one underscore.
pub fn dylibExports(arena: Allocator, bytes: []const u8) Error![]const []const u8 {
    const m = std.macho;
    const h = try structAt(m.mach_header_64, bytes, 0, .little);
    if (h.magic != m.MH_MAGIC_64 or h.filetype != m.MH_DYLIB) return error.Malformed;
    var commands = try sliceOf(bytes, @sizeOf(m.mach_header_64), h.sizeofcmds);
    for (0..h.ncmds) |_| {
        const cmd = try structAt(m.load_command, commands, 0, .little);
        if (cmd.cmdsize < @sizeOf(m.load_command) or cmd.cmdsize > commands.len) return error.Malformed;
        if (cmd.cmd == .SYMTAB) {
            const table = try structAt(m.symtab_command, commands[0..cmd.cmdsize], 0, .little);
            const strings = try sliceOf(bytes, table.stroff, table.strsize);
            const size = @sizeOf(m.nlist_64);
            const symbols = try sliceOf(bytes, table.symoff, @as(u64, table.nsyms) * size);
            var names: std.ArrayList([]const u8) = .empty;
            for (0..table.nsyms) |i| {
                const sym = symbols[i * size ..][0..size];
                const flags = sym[4];
                if (flags & (m.N_STAB | m.N_PEXT | m.N_EXT | m.N_TYPE) != (m.N_EXT | m.N_SECT)) continue;
                const name = try string(strings, mem.readInt(u32, sym[0..4], .little));
                // Linker metadata for the image and its C++ finalizers.
                if (mem.eql(u8, name, "___dso_handle") or mem.eql(u8, name, "__mh_dylib_header")) continue;
                try names.append(arena, mem.cutPrefix(u8, name, "_") orelse name);
            }
            return names.items;
        }
        commands = commands[cmd.cmdsize..];
    }
    return error.Malformed;
}

/// An ELF file: a shared object or an executable, of either class and byte order.
pub const Elf = struct {
    bytes: []const u8,
    header: elf.Header,
    /// The program interpreter (PT_INTERP), as /lib64/ld-linux-x86-64.so.2.
    interpreter: ?[]const u8,
    /// The libraries of DT_NEEDED, in their order.
    needed: []const []const u8,
    soname: ?[]const u8,
    rpath: ?[]const u8,
    runpath: ?[]const u8,
    /// Every symbol of the dynamic symbol table but the null one, in table order: those it
    /// defines and those it takes from other libraries.
    symbols: []const Symbol,
    /// The versions the file defines (SHT_GNU_verdef), the base one, its own name, among them.
    definitions: []const Definition,
    /// The versions it needs, library by library (SHT_GNU_verneed).
    needs: []const Need,

    pub const Symbol = struct {
        name: []const u8,
        /// The version node, or null for a symbol with no version (local or global index).
        version: ?[]const u8,
        /// Whether `version` is not the default one of the name: a definition made with
        /// `name@NODE` rather than `name@@NODE`, or any reference to a needed version.
        hidden: bool,
        /// The section index; elf.SHN_UNDEF for a symbol another library defines.
        section: u16,
        bind: elf.STB,
        type: elf.STT,
        value: u64,
        size: u64,

        pub fn isDefined(s: Symbol) bool {
            return s.section != elf.SHN_UNDEF;
        }

        /// Whether `nm -D` prints the symbol: not a section's or a file's, which it counts
        /// among debugging symbols.
        pub fn isListed(s: Symbol) bool {
            return s.type != .SECTION and s.type != .FILE;
        }

        /// The name as `nm -D` prints it: "name@@NODE" for a default version, "name@NODE" for
        /// another, the name alone when it has none or is the symbol of a version node itself.
        pub fn nmName(s: Symbol, gpa: Allocator) Allocator.Error![]const u8 {
            const version = s.version orelse return s.name;
            if (s.section == elf.SHN_ABS and mem.eql(u8, version, s.name)) return s.name;
            return std.fmt.allocPrint(gpa, "{s}{s}{s}", .{
                s.name, if (s.hidden) "@" else "@@", version,
            });
        }
    };

    pub const Definition = struct {
        name: []const u8,
        /// The index symbols name it by.
        index: u16,
        /// Whether it is the file's own entry (VER_FLG_BASE) rather than a node.
        base: bool,
    };

    pub const Need = struct {
        /// The library the versions are needed of, as libc.so.6.
        file: []const u8,
        versions: []const NeededVersion,
    };

    pub const NeededVersion = struct {
        name: []const u8,
        index: u16,
        weak: bool,
    };

    pub fn parse(gpa: Allocator, bytes: []const u8) Error!Elf {
        if (!mem.startsWith(u8, bytes, elf.MAGIC)) return error.NotElf;
        var reader: Io.Reader = .fixed(bytes);
        const header = elf.Header.read(&reader) catch |err| switch (err) {
            error.InvalidElfMagic => return error.NotElf,
            else => return error.Malformed,
        };
        var e: Elf = .{
            .bytes = bytes,
            .header = header,
            .interpreter = null,
            .needed = &.{},
            .soname = null,
            .rpath = null,
            .runpath = null,
            .symbols = &.{},
            .definitions = &.{},
            .needs = &.{},
        };
        try e.readProgramHeaders();
        try e.readSections(gpa);
        return e;
    }

    /// The defined symbols that `nm -D --defined-only` lists, in table order.
    pub fn definedSymbols(e: Elf, gpa: Allocator) Allocator.Error![]const Symbol {
        var list: std.ArrayList(Symbol) = .empty;
        for (e.symbols) |s| {
            if (s.isDefined() and s.isListed()) try list.append(gpa, s);
        }
        return list.items;
    }

    /// Every version needed, of whichever library, as "GLIBC_2.34", in the file's order.
    pub fn neededVersionNames(e: Elf, gpa: Allocator) Allocator.Error![]const []const u8 {
        var list: std.ArrayList([]const u8) = .empty;
        for (e.needs) |need| for (need.versions) |v| try list.append(gpa, v.name);
        return list.items;
    }

    fn readProgramHeaders(e: *Elf) Error!void {
        const h = e.header;
        const size: u64 = if (h.is_64) @sizeOf(elf.Elf64.Phdr) else @sizeOf(elf.Elf32.Phdr);
        if (h.phnum == 0) return;
        _ = try e.slice(h.phoff, size * h.phnum);
        var it = h.iterateProgramHeadersBuffer(e.bytes);
        while (it.next() catch return error.Malformed) |phdr| {
            if (phdr.type != .INTERP) continue;
            const text = try e.slice(phdr.offset, phdr.filesz);
            e.interpreter = mem.sliceTo(text, 0);
        }
    }

    fn readSections(e: *Elf, gpa: Allocator) Error!void {
        const h = e.header;
        if (h.shnum == 0) return;
        const entry: u64 = if (h.is_64) @sizeOf(elf.Elf64_Shdr) else @sizeOf(elf.Elf32_Shdr);
        _ = try e.slice(h.shoff, entry * h.shnum);
        const sections = try gpa.alloc(elf.Elf64_Shdr, h.shnum);
        var it = h.iterateSectionHeadersBuffer(e.bytes);
        for (sections) |*s| s.* = (it.next() catch return error.Malformed) orelse
            return error.Malformed;

        var dynsym: ?elf.Elf64_Shdr = null;
        var versym: ?elf.Elf64_Shdr = null;
        for (sections) |s| switch (s.sh_type) {
            @backingInt(elf.SHT.DYNAMIC) => try e.readDynamic(gpa, sections, s),
            @backingInt(elf.SHT.DYNSYM) => dynsym = s,
            @backingInt(elf.SHT.GNU_VERSYM) => versym = s,
            @backingInt(elf.SHT.GNU_VERDEF) => try e.readDefinitions(gpa, sections, s),
            @backingInt(elf.SHT.GNU_VERNEED) => try e.readNeeds(gpa, sections, s),
            else => {},
        };
        if (dynsym) |s| try e.readSymbols(gpa, sections, s, versym);
    }

    fn readDynamic(e: *Elf, gpa: Allocator, sections: []const elf.Elf64_Shdr, s: elf.Elf64_Shdr) Error!void {
        const strings = try e.linkedStrings(sections, s);
        _ = try e.slice(s.sh_offset, s.sh_size);
        var needed: std.ArrayList([]const u8) = .empty;
        var it = e.header.iterateDynamicSectionBuffer(e.bytes, s.sh_offset, s.sh_size);
        while (it.next() catch return error.Malformed) |dyn| {
            switch (dyn.d_tag) {
                elf.DT_NULL => break,
                elf.DT_NEEDED => try needed.append(gpa, try string(strings, dyn.d_val)),
                elf.DT_SONAME => e.soname = try string(strings, dyn.d_val),
                elf.DT_RPATH => e.rpath = try string(strings, dyn.d_val),
                elf.DT_RUNPATH => e.runpath = try string(strings, dyn.d_val),
                else => {},
            }
        }
        e.needed = needed.items;
    }

    fn readSymbols(
        e: *Elf,
        gpa: Allocator,
        sections: []const elf.Elf64_Shdr,
        s: elf.Elf64_Shdr,
        versym: ?elf.Elf64_Shdr,
    ) Error!void {
        const strings = try e.linkedStrings(sections, s);
        const entry: u64 = if (e.header.is_64) @sizeOf(elf.Elf64.Sym) else @sizeOf(elf.Elf32.Sym);
        const table = try e.slice(s.sh_offset, s.sh_size);
        const count = table.len / entry;
        const versions: []const u8 = if (versym) |v| try e.slice(v.sh_offset, v.sh_size) else "";
        if (count == 0) return;
        const symbols = try gpa.alloc(Symbol, count - 1);
        var reader: Io.Reader = .fixed(table[@intCast(entry)..]);
        for (symbols, 1..) |*sym, i| {
            const raw: elf.Elf64.Sym = if (e.header.is_64)
                reader.takeStruct(elf.Elf64.Sym, e.header.endian) catch return error.Malformed
            else sym32: {
                const sym32 = reader.takeStruct(elf.Elf32.Sym, e.header.endian) catch
                    return error.Malformed;
                break :sym32 .{
                    .name = sym32.name,
                    .info = sym32.info,
                    .other = sym32.other,
                    .shndx = sym32.shndx,
                    .value = sym32.value,
                    .size = sym32.size,
                };
            };
            sym.* = .{
                .name = try string(strings, raw.name),
                .version = null,
                .hidden = false,
                .section = raw.shndx,
                .bind = raw.info.bind,
                .type = raw.info.type,
                .value = raw.value,
                .size = raw.size,
            };
            if (versions.len >= 2 * (i + 1)) {
                const v: elf.Versym = @bitCast(mem.readInt(u16, versions[2 * i ..][0..2], e.header.endian));
                if (v.VERSION > @backingInt(elf.VER_NDX.GLOBAL)) {
                    sym.version = e.versionName(v.VERSION) orelse return error.Malformed;
                    sym.hidden = v.HIDDEN or !sym.isDefined();
                }
            }
        }
        e.symbols = symbols;
    }

    /// The name of version index `index`, a definition's or a needed one's.
    fn versionName(e: *const Elf, index: u16) ?[]const u8 {
        for (e.definitions) |d| if (d.index == index) return d.name;
        for (e.needs) |n| for (n.versions) |v| if (v.index == index) return v.name;
        return null;
    }

    fn readDefinitions(e: *Elf, gpa: Allocator, sections: []const elf.Elf64_Shdr, s: elf.Elf64_Shdr) Error!void {
        const strings = try e.linkedStrings(sections, s);
        const area = try e.slice(s.sh_offset, s.sh_size);
        var list: std.ArrayList(Definition) = .empty;
        var at: u64 = 0;
        // sh_info is the number of entries; the chain of vd_next ends them too.
        for (0..s.sh_info) |_| {
            const def = try structAt(elf.Verdef, area, at, e.header.endian);
            if (def.cnt != 0) {
                const aux = try structAt(elf.Verdaux, area, at + def.aux, e.header.endian);
                try list.append(gpa, .{
                    .name = try string(strings, aux.name),
                    .index = @backingInt(def.ndx),
                    .base = def.flags & elf.VER_FLG_BASE != 0,
                });
            }
            if (def.next == 0) break;
            at += def.next;
        }
        e.definitions = list.items;
    }

    fn readNeeds(e: *Elf, gpa: Allocator, sections: []const elf.Elf64_Shdr, s: elf.Elf64_Shdr) Error!void {
        const strings = try e.linkedStrings(sections, s);
        const area = try e.slice(s.sh_offset, s.sh_size);
        var list: std.ArrayList(Need) = .empty;
        var at: u64 = 0;
        for (0..s.sh_info) |_| {
            const need = try structAt(elf.Verneed, area, at, e.header.endian);
            var versions: std.ArrayList(NeededVersion) = .empty;
            var aux_at = at + need.aux;
            for (0..need.cnt) |_| {
                const aux = try structAt(elf.Vernaux, area, aux_at, e.header.endian);
                try versions.append(gpa, .{
                    .name = try string(strings, aux.name),
                    .index = aux.other & 0x7fff,
                    .weak = aux.flags & elf.VER_FLG_WEAK != 0,
                });
                if (aux.next == 0) break;
                aux_at += aux.next;
            }
            try list.append(gpa, .{ .file = try string(strings, need.file), .versions = versions.items });
            if (need.next == 0) break;
            at += need.next;
        }
        e.needs = list.items;
    }

    /// The string table a section's sh_link names.
    fn linkedStrings(e: *const Elf, sections: []const elf.Elf64_Shdr, s: elf.Elf64_Shdr) Error![]const u8 {
        if (s.sh_link >= sections.len) return error.Malformed;
        const t = sections[s.sh_link];
        if (t.sh_type != @backingInt(elf.SHT.STRTAB)) return error.Malformed;
        return e.slice(t.sh_offset, t.sh_size);
    }

    fn slice(e: *const Elf, offset: u64, size: u64) Error![]const u8 {
        return sliceOf(e.bytes, offset, size);
    }
};

/// A PE image: an executable or a DLL, PE32 or PE32+.
pub const Pe = struct {
    bytes: []const u8,
    header: coff.Header,
    magic: coff.OptionalHeader.Magic,
    /// The data directories, the absent ones zero; there are always sixteen.
    directories: [coff.IMAGE_NUMBEROF_DIRECTORY_ENTRIES]coff.ImageDataDirectory,
    sections: []const coff.SectionHeader,

    pub fn parse(gpa: Allocator, bytes: []const u8) Error!Pe {
        if (!mem.startsWith(u8, bytes, "MZ")) return error.NoMz;
        const pe_at = mem.readInt(u32, (try sliceOf(bytes, coff.pe_pointer_offset, 4))[0..4], .little);
        if (!mem.eql(u8, try sliceOf(bytes, pe_at, 4), coff.pe_signature)) return error.NoPeSignature;
        const header = try structAt(coff.Header, bytes, pe_at + 4, .little);
        const optional_at = pe_at + 4 + @sizeOf(coff.Header);
        const standard = try structAt(coff.OptionalHeader, bytes, optional_at, .little);
        const directories_at: u64, const count = switch (standard.magic) {
            .PE32 => .{
                optional_at + @sizeOf(coff.OptionalHeader.PE32),
                (try structAt(coff.OptionalHeader.PE32, bytes, optional_at, .little)).number_of_rva_and_sizes,
            },
            .@"PE32+" => .{
                optional_at + @sizeOf(coff.OptionalHeader.@"PE32+"),
                (try structAt(coff.OptionalHeader.@"PE32+", bytes, optional_at, .little)).number_of_rva_and_sizes,
            },
            _ => return error.Malformed,
        };
        var pe: Pe = .{
            .bytes = bytes,
            .header = header,
            .magic = standard.magic,
            .directories = @splat(.{ .virtual_address = 0, .size = 0 }),
            .sections = &.{},
        };
        for (pe.directories[0..@min(count, pe.directories.len)], 0..) |*d, i| {
            d.* = try structAt(coff.ImageDataDirectory, bytes, directories_at + 8 * i, .little);
        }
        const sections = try gpa.alloc(coff.SectionHeader, header.number_of_sections);
        const sections_at = optional_at + header.size_of_optional_header;
        for (sections, 0..) |*s, i| {
            s.* = try structAt(coff.SectionHeader, bytes, sections_at + @sizeOf(coff.SectionHeader) * i, .little);
        }
        pe.sections = sections;
        return pe;
    }

    pub fn isDll(pe: Pe) bool {
        return pe.header.flags.DLL;
    }

    pub fn directory(pe: Pe, entry: coff.IMAGE.DIRECTORY_ENTRY) coff.ImageDataDirectory {
        return pe.directories[@backingInt(entry)];
    }

    /// The file offset of a relative virtual address. A section is taken to span the larger of
    /// its virtual size and its size in the file.
    pub fn offsetOf(pe: Pe, rva: u32) Error!u64 {
        for (pe.sections) |s| {
            const size = @max(s.virtual_size, s.size_of_raw_data);
            if (rva >= s.virtual_address and rva - s.virtual_address < size)
                return @as(u64, s.pointer_to_raw_data) + (rva - s.virtual_address);
        }
        return error.Malformed;
    }

    /// The string at a relative virtual address, up to its NUL.
    pub fn stringAt(pe: Pe, rva: u32) Error![]const u8 {
        const at = try pe.offsetOf(rva);
        if (at >= pe.bytes.len) return error.Malformed;
        const rest = pe.bytes[@intCast(at)..];
        const end = mem.findScalar(u8, rest, 0) orelse return error.Malformed;
        return rest[0..end];
    }

    /// The names of the export table, in its order (by name, as the linker sorts them).
    pub fn exports(pe: Pe, gpa: Allocator) Error![]const []const u8 {
        const dir = pe.directory(.EXPORT);
        if (dir.virtual_address == 0) return &.{};
        const table = try structAt(coff.ExportDirectoryTable, pe.bytes, try pe.offsetOf(dir.virtual_address), .little);
        const names = try gpa.alloc([]const u8, table.number_of_names);
        const pointers = try pe.offsetOf(table.name_pointer_table_rva);
        for (names, 0..) |*name, i| {
            const entry = try structAt(coff.ExportNamePointerTableEntry, pe.bytes, pointers + 4 * i, .little);
            name.* = try pe.stringAt(entry.name_rva);
        }
        return names;
    }

    /// The DLLs of the import directory, in its order, as the file spells them.
    pub fn imports(pe: Pe, gpa: Allocator) Error![]const []const u8 {
        const dir = pe.directory(.IMPORT);
        if (dir.virtual_address == 0) return &.{};
        var list: std.ArrayList([]const u8) = .empty;
        var at = try pe.offsetOf(dir.virtual_address);
        while (true) : (at += @sizeOf(coff.ImportDirectoryEntry)) {
            const entry = try structAt(coff.ImportDirectoryEntry, pe.bytes, at, .little);
            if (entry.name_rva == 0) break;
            try list.append(gpa, try pe.stringAt(entry.name_rva));
        }
        return list.items;
    }

    /// The bytes of the first version resource (RT_VERSION, of the first name and language
    /// that has one), or null when there is none.
    pub fn versionResource(pe: Pe) Error!?[]const u8 {
        const rt_version = 16;
        const dir = pe.directory(.RESOURCE);
        if (dir.virtual_address == 0) return null;
        const base = try pe.offsetOf(dir.virtual_address);
        var types = try ResourceDirectory.at(pe.bytes, base, 0);
        while (try types.next()) |t| {
            if (t.name != rt_version) continue;
            const names_at = t.subdirectory() orelse continue;
            var names = try ResourceDirectory.at(pe.bytes, base, names_at);
            while (try names.next()) |n| {
                const languages_at = n.subdirectory() orelse continue;
                var languages = try ResourceDirectory.at(pe.bytes, base, languages_at);
                while (try languages.next()) |l| {
                    if (l.subdirectory() != null) continue;
                    const data = try structAt(ResourceDataEntry, pe.bytes, base + l.offset, .little);
                    return try sliceOf(pe.bytes, try pe.offsetOf(data.rva), data.size);
                }
            }
        }
        return null;
    }

    const ResourceDataEntry = extern struct {
        rva: u32,
        size: u32,
        code_page: u32,
        reserved: u32,
    };

    /// The entries of one table of the resource tree, named ones first.
    const ResourceDirectory = struct {
        bytes: []const u8,
        entries: u64,
        count: u32,
        index: u32 = 0,

        const Entry = extern struct {
            /// An identifier, or with the high bit set the offset of a name.
            name: u32,
            /// With the high bit set the offset of a table below, else of a data entry.
            offset: u32,

            fn subdirectory(entry: Entry) ?u32 {
                if (entry.offset & 0x8000_0000 == 0) return null;
                return entry.offset & 0x7fff_ffff;
            }
        };

        fn at(bytes: []const u8, base: u64, offset: u32) Error!ResourceDirectory {
            const table = base + offset;
            const counts = try sliceOf(bytes, table + 12, 4);
            return .{
                .bytes = bytes,
                .entries = table + 16,
                .count = @as(u32, mem.readInt(u16, counts[0..2], .little)) +
                    mem.readInt(u16, counts[2..4], .little),
            };
        }

        fn next(d: *ResourceDirectory) Error!?Entry {
            if (d.index == d.count) return null;
            defer d.index += 1;
            return try structAt(Entry, d.bytes, d.entries + 8 * @as(u64, d.index), .little);
        }
    };
};

/// A version resource (VS_VERSION_INFO) as Windows' version functions read it.
pub const VersionInfo = struct {
    /// The numbers of VS_FIXEDFILEINFO, or null when it is absent or has the wrong signature.
    fixed: ?Fixed,
    /// The tables of StringFileInfo, in their order; a table that comes twice is the later one
    /// in the place of the first, and so is a string within a table.
    tables: []const StringTable,
    /// The (language, code page) pairs of VarFileInfo's Translation.
    translations: []const Translation,

    pub const Fixed = struct {
        file: [4]u16,
        product: [4]u16,
    };

    pub const StringTable = struct {
        /// Its key, the language and code page in eight hexadecimal digits: "040904B0".
        key: []const u8,
        strings: []const String,

        pub fn get(table: StringTable, key: []const u8) ?[]const u8 {
            for (table.strings) |s| if (mem.eql(u8, s.key, key)) return s.value;
            return null;
        }
    };

    pub const String = struct {
        key: []const u8,
        /// The value without the NULs that end it.
        value: []const u8,
    };

    pub const Translation = struct {
        language: u16,
        code_page: u16,
    };

    const fixed_signature = 0xFEEF04BD;

    /// Reads the resource's bytes: an error when they are not a VS_VERSION_INFO block.
    pub fn parse(gpa: Allocator, blob: []const u8) Error!VersionInfo {
        const root = try Block.parse(gpa, blob, 0);
        if (!mem.eql(u8, root.key, "VS_VERSION_INFO")) return error.Malformed;
        var info: VersionInfo = .{ .fixed = null, .tables = &.{}, .translations = &.{} };
        if (root.value.len >= 52 and mem.readInt(u32, root.value[0..4], .little) == fixed_signature) {
            const v = root.value;
            info.fixed = .{
                .file = versionNumbers(v[8..16]),
                .product = versionNumbers(v[16..24]),
            };
        }
        var tables: std.StringArrayHashMapUnmanaged(std.StringArrayHashMapUnmanaged([]const u8)) = .empty;
        var translations: std.ArrayList(Translation) = .empty;
        for (root.children) |child| {
            if (mem.eql(u8, child.key, "StringFileInfo")) {
                for (child.children) |table| {
                    var strings: std.StringArrayHashMapUnmanaged([]const u8) = .empty;
                    for (table.children) |s| {
                        const value = try utf16ToUtf8(gpa, s.value);
                        try strings.put(gpa, s.key, mem.trimEnd(u8, value, "\x00"));
                    }
                    try tables.put(gpa, table.key, strings);
                }
            } else if (mem.eql(u8, child.key, "VarFileInfo")) {
                for (child.children) |v| {
                    if (!mem.eql(u8, v.key, "Translation")) continue;
                    var i: usize = 0;
                    while (i + 4 <= v.value.len) : (i += 4) {
                        try translations.append(gpa, .{
                            .language = mem.readInt(u16, v.value[i..][0..2], .little),
                            .code_page = mem.readInt(u16, v.value[i + 2 ..][0..2], .little),
                        });
                    }
                    if (i != v.value.len) return error.Malformed;
                }
            }
        }
        const list = try gpa.alloc(StringTable, tables.count());
        for (list, tables.keys(), tables.values()) |*t, key, strings| {
            const pairs = try gpa.alloc(String, strings.count());
            for (pairs, strings.keys(), strings.values()) |*p, k, v| p.* = .{ .key = k, .value = v };
            t.* = .{ .key = key, .strings = pairs };
        }
        info.tables = list;
        info.translations = translations.items;
        return info;
    }

    /// The ProductName of the first table that has one, or null.
    pub fn productName(info: VersionInfo) ?[]const u8 {
        for (info.tables) |t| if (t.get("ProductName")) |name| return name;
        return null;
    }

    fn versionNumbers(bytes: *const [8]u8) [4]u16 {
        const ms = mem.readInt(u32, bytes[0..4], .little);
        const ls = mem.readInt(u32, bytes[4..8], .little);
        return .{ @truncate(ms >> 16), @truncate(ms), @truncate(ls >> 16), @truncate(ls) };
    }

    /// One block of the resource: a length, the length of its value, its type (1 text, 0
    /// binary), a key in UTF-16, its value and the blocks within it, each on four bytes.
    const Block = struct {
        key: []const u8,
        /// The value's bytes: for text, UTF-16 with its NUL.
        value: []const u8,
        children: []const Block,
        /// The offset just past it.
        end: usize,

        fn parse(gpa: Allocator, blob: []const u8, at: usize) Error!Block {
            const head = try sliceOf(blob, at, 6);
            const length = mem.readInt(u16, head[0..2], .little);
            const value_length = mem.readInt(u16, head[2..4], .little);
            const kind = mem.readInt(u16, head[4..6], .little);
            if (length < 6) return error.Malformed;
            const end = at + length;
            if (end > blob.len) return error.Malformed;
            var p = at + 6;
            var key_end = p;
            while (true) : (key_end += 2) {
                const unit = try sliceOf(blob, key_end, 2);
                if (unit[0] == 0 and unit[1] == 0) break;
            }
            const key = try utf16ToUtf8(gpa, blob[p..key_end]);
            p = mem.alignForward(usize, key_end + 2, 4);
            const value_bytes: usize = if (kind == 1) @as(usize, value_length) * 2 else value_length;
            const value = try sliceOf(blob, p, value_bytes);
            p = mem.alignForward(usize, p + value_bytes, 4);
            var children: std.ArrayList(Block) = .empty;
            while (p < end) {
                const child = try Block.parse(gpa, blob, p);
                try children.append(gpa, child);
                p = mem.alignForward(usize, child.end, 4);
            }
            return .{ .key = key, .value = value, .children = children.items, .end = end };
        }
    };
};

/// UTF-16LE bytes as UTF-8; an error for an odd length or an unpaired surrogate.
fn utf16ToUtf8(gpa: Allocator, bytes: []const u8) Error![]u8 {
    if (bytes.len % 2 != 0) return error.Malformed;
    const units = try gpa.alloc(u16, bytes.len / 2);
    defer gpa.free(units);
    for (units, 0..) |*u, i| u.* = mem.readInt(u16, bytes[2 * i ..][0..2], .little);
    return std.unicode.utf16LeToUtf8Alloc(gpa, units) catch |err| switch (err) {
        error.OutOfMemory => error.OutOfMemory,
        else => error.Malformed,
    };
}

fn sliceOf(bytes: []const u8, offset: u64, size: u64) Error![]const u8 {
    if (offset > bytes.len or size > bytes.len - offset) return error.Malformed;
    return bytes[@intCast(offset)..][0..@intCast(size)];
}

fn structAt(comptime T: type, bytes: []const u8, offset: u64, endian: std.lang.Endian) Error!T {
    var reader: Io.Reader = .fixed(try sliceOf(bytes, offset, @sizeOf(T)));
    return reader.takeStruct(T, endian) catch unreachable;
}

/// The NUL-terminated string at `offset` of a string table.
fn string(table: []const u8, offset: u64) Error![]const u8 {
    if (offset >= table.len) return error.Malformed;
    const rest = table[@intCast(offset)..];
    const end = mem.findScalar(u8, rest, 0) orelse return error.Malformed;
    return rest[0..end];
}

test "a file of neither kind" {
    try std.testing.expectEqual(Kind.other, kindOf("#!/bin/sh\n"));
    try std.testing.expectError(error.NotElf, Elf.parse(std.testing.allocator, "MZ"));
    try std.testing.expectError(error.NoMz, Pe.parse(std.testing.allocator, "\x7fELF"));
}

test "a PE file cut short" {
    var bytes: [0x40]u8 = @splat(0);
    bytes[0] = 'M';
    bytes[1] = 'Z';
    bytes[0x3c] = 0x80;
    try std.testing.expectError(error.Malformed, Pe.parse(std.testing.allocator, &bytes));
}
