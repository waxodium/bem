// 
//  zig run tools/bundle.zig -- [out.c]
//  (default: build/bem.c)
//  
//
const std = @import("std");

const Section = struct {
    path: []const u8,
    note: []const u8,
};

const sections = [_]Section{
    .{ .path = "src/error.h", .note = "error codes and messages" },
    .{ .path = "src/bem.h", .note = "shared declarations" },
    .{ .path = "src/error.c", .note = "diagnostics and CLI output" },
    .{ .path = "src/lexer.c", .note = "source text to tokens" },
    .{ .path = "src/keyword.c", .note = "keyword table" },
    .{ .path = "src/parser.c", .note = "tokens to syntax tree" },
    .{ .path = "src/func.c", .note = "builtin registry" },
    .{ .path = "src/out.c", .note = "emission" },
    .{ .path = "src/read.c", .note = "file loading" },
    .{ .path = "src/cli.h", .note = "evaluator and command-line engine" },
    .{ .path = "src/main.c", .note = "entry point" },
};

const dropped = [_][]const u8{
    "#include \"error.h\"",
    "#include \"bem.h\"",
    "#include \"cli.h\"",
    "#ifndef BEM_ERROR_H",
    "#define BEM_ERROR_H",
    "#ifndef BEM_H",
    "#define BEM_H",
    "#ifndef BEM_CLI_H",
    "#define BEM_CLI_H",
};

fn isDropped(line: []const u8) bool {
    const trimmed = std.mem.trim(u8, line, " \t\r");
    for (dropped) |pattern| {
        if (std.mem.eql(u8, trimmed, pattern)) return true;
    }
    return false;
}

fn isTrailingGuard(line: []const u8, rest: []const u8) bool {
    const trimmed = std.mem.trim(u8, line, " \t\r");
    if (!std.mem.startsWith(u8, trimmed, "#endif")) return false;
    var it = std.mem.splitScalar(u8, rest, '\n');
    while (it.next()) |next| {
        if (std.mem.trim(u8, next, " \t\r").len != 0) return false;
    }
    return true;
}

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const io = init.io;
    const dir = std.Io.Dir.cwd();

    const argv = try init.minimal.args.toSlice(arena);
    const out_path = if (argv.len > 1) argv[1] else "build/bem.c";

    if (std.fs.path.dirname(out_path)) |parent| {
        dir.createDirPath(io, parent) catch {};
    }

    var out: std.ArrayList(u8) = .empty;
    try out.appendSlice(arena,
        \\// DO NOT EDIT, Generated file by bundle.zig.
        \\// Amalgamation of Bem Compiler.
        \\
        \\
    );

    for (sections) |section| {
        try out.appendSlice(arena, "/* ==== ");
        try out.appendSlice(arena, section.path);
        try out.appendSlice(arena, " - ");
        try out.appendSlice(arena, section.note);
        try out.appendSlice(arena, " ==== */\n");

        const text = try dir.readFileAlloc(io, section.path, arena, .limited(32 * 1024 * 1024));
        var it = std.mem.splitScalar(u8, text, '\n');
        while (it.next()) |line| {
            if (isDropped(line)) continue;
            if (isTrailingGuard(line, it.rest())) continue;
            try out.appendSlice(arena, line);
            try out.appendSlice(arena, "\n");
        }

        try out.appendSlice(arena, "\n");
    }

    try dir.writeFile(io, .{ .sub_path = out_path, .data = out.items });
}
