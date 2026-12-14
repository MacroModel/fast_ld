"""Run with python3 tests/elf_regression.py /path/to/fld on x86-64 Linux."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import zlib
import sys
import tempfile
import unittest

FLD = str(Path(sys.argv.pop(1)).resolve())
CC = os.environ.get("CLANG", "clang")


def run(*args, fail=False):
    p = subprocess.run(args, text=True, capture_output=True, timeout=30)
    if (p.returncode != 0) != fail or p.returncode < 0:
        raise AssertionError(f"{' '.join(args)} returned {p.returncode}\n{p.stderr}")
    return p.stderr if fail else p.stdout


def compile_source(name, code, *flags):
    Path(name).write_text(code)
    run(CC, "-c", "-fPIC", *flags, name, "-o", name.split(".")[0] + ".o")


def elf_section(path, name):
    data = Path(path).read_bytes()
    offset = struct.unpack_from("<Q", data, 40)[0]
    n, strings = struct.unpack_from("<HH", data, 60)
    headers = list(struct.iter_unpack("<IIQQQQIIQQ", data[offset:offset + n * 64]))
    start = headers[strings][4]
    for h in headers:
        if data.startswith(name.encode() + b"\0", start + h[0]):
            return data[h[4]:h[4] + h[5]]
    raise AssertionError(f"missing {name} in {path}")


class ElfRegression(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.addCleanup(os.chdir, Path.cwd())
        os.chdir(tmp.name)

    def test_archive_growth(self):
        # Force multiple overflow pages as well as the normal preallocation path.
        compile_source("root.c", "extern int f(void); int main(void){return f()!=42;}")
        compile_source("a.c", "extern int g(void); int f(void){return g();}\n" +
                       "".join(f"int value{i}={i};\n" for i in range(4096)))
        compile_source("b.c", "int g(void){return 42;}")
        run("ar", "rcs", "libtest.a", "a.o", "b.o")
        hashes = set()
        for policy in ("--archive-prealloc", "--no-archive-prealloc"):
            run(CC, "--ld-path=" + FLD, "root.o", "libtest.a", "-Wl," + policy, "-o", "app")
            run("./app")
            self.assertEqual(run("nm", "app").count(" value"), 4096)
            hashes.add(hashlib.sha256(Path("app").read_bytes()).digest())
        self.assertEqual(len(hashes), 1)

    def test_unaligned_archive_relocations(self):
        compile_source("main.c", "extern int f(void); int main(void){return f()!=42;}")
        compile_source("f.S", """
.text
.globl f
f: mov table(%rip),%rax
mov (%rax),%eax
ret
.data
answer: .long 42
table:
.rept 32
.quad answer
.endr
.section .note.GNU-stack,"",@progbits
""")
        # No archive index. The first ELF object starts after 8 + 60 bytes.
        run("ar", "rcS", "lib.a", "f.o")
        self.assertEqual(Path("lib.a").read_bytes().index(b"\x7fELF") % 8, 4)
        hashes = set()
        for policy in ("--mmap-relocs", "--no-mmap-relocs"):
            run(CC, "--ld-path=" + FLD, "main.o", "-Wl,--whole-archive", "lib.a",
                "-Wl,--no-whole-archive,--build-id=fast," + policy, "-o", "app")
            run("./app")
            hashes.add(hashlib.sha256(Path("app").read_bytes()).digest())
        self.assertEqual(len(hashes), 1)

    def test_local_got_and_dynamic_reloc_order(self):
        # Both inputs reuse the same local symbol names and indices. Each
        # pair of GOT references must share a slot only within its own file.
        for tag, value in (("a", 17), ("b", 25)):
            compile_source(tag + ".S", f"""
.text
.globl get_{tag}
get_{tag}:
    mov value@GOTPCREL(%rip), %rax
    mov value@GOTPCREL(%rip), %rdx
    cmp %rax, %rdx
    jne bad
    cmp ptr(%rip), %rax
    jne bad
    mov (%rax), %eax
    ret
bad:
    xor %eax, %eax
    ret
.data
.p2align 3
ptr: .quad value
value: .long {value}
.section .note.GNU-stack,"",@progbits
""", "-Wa,-mrelax-relocations=no")
        compile_source("main.c", "int get_a(void), get_b(void);"
                       "int main(void){return get_a()!=17 || get_b()!=25;}")
        hashes = set()
        for threads in (1, 8):
            for policy in ("--mmap-relocs", "--no-mmap-relocs"):
                run(CC, "--ld-path=" + FLD, "-pie", "main.o", "b.o", "a.o",
                    f"-Wl,--thread-count={threads},{policy}", "-o", "app")
                run("./app")
                hashes.add(hashlib.sha256(Path("app").read_bytes()).digest())
        self.assertEqual(len(hashes), 1)

    def test_local_initial_exec_tls(self):
        # A repeated -4 addend would read the preceding TLS word instead.
        compile_source("tls.S", """
.text
.globl read_key
read_key:
    mov key@GOTTPOFF(%rip), %rax
    mov %fs:(%rax), %eax
    ret
.section .tdata,"awT",@progbits
.balign 16
.long 99
key: .long 42
.section .note.GNU-stack,"",@progbits
""")
        compile_source("main.c", "int read_key(void); int main(void){return read_key()!=42;}")
        for mode in ("-pie", "-no-pie"):
            run(CC, "--ld-path=" + FLD, mode, "tls.o", "main.o", "-o", "app")
            run("./app")

    def test_reused_output_section_gaps(self):
        # Force alignment gaps on both sides of several parallel write ranges.
        compile_source("parts.S", "".join(
            f'.section .rodata.part{i},"a",@progbits\n.p2align 6\n.byte {i + 1}\n'
            for i in range(129)))
        run(FLD, "-shared", "--no-reuse-output", "--thread-count=1",
            "parts.o", "-o", "output.so")
        path = Path("output.so")
        ref = path.read_bytes()
        data = elf_section(path, ".rodata")
        self.assertEqual(data[::64], bytes(range(1, 130)))
        start = ref.index(data)
        for threads in (8, 1):
            with path.open("r+b") as f:
                f.seek(start)
                f.write(b"\xa5" * len(data))
            inode = path.stat().st_ino
            run(FLD, "-shared", "--reuse-output", f"--thread-count={threads}",
                "parts.o", "-o", str(path))
            self.assertEqual(path.stat().st_ino, inode)
            self.assertEqual(path.read_bytes(), ref)

    def test_streamed_relocation_boundaries(self):
        # Unsorted relocations spanning 256 KiB and 1 MiB tile boundaries.
        compile_source("tiles.S", """
.text
.globl _start
_start: ret
.section .debug_tiles,"",@progbits
.balign 1048576
.zero 4194304
.reloc 2097149, R_X86_64_64, _start+7
.reloc 1310717, R_X86_64_64, _start+3
.reloc 3145730, R_X86_64_64, _start+11
""")
        for algo in ("fast", "sha256", "sha1", "md5", "none"):
            cmd = [FLD, "tiles.o", "-o", "out", "--build-id=" + algo]
            run(*cmd, "--no-fused-output", "--no-mmap-relocs")
            reference = Path("out").read_bytes()
            stats = run(*cmd, "--perf", "--stream-threshold-mb=2", "--thread-count=4")
            self.assertRegex(stats, r"fused / streaming\s*:\s*1 / 1")
            self.assertEqual(hashlib.sha256(Path("out").read_bytes()).digest(),
                             hashlib.sha256(reference).digest(), algo)

    def test_merge_debug_strings(self):
        for i in range(3):
            compile_source(f"debug{i}.S", f"""
.section .debug_str,"MS",@progbits,1
.asciz "prefix{i}"
.Lshared: .asciz "shared-{('x' * 300)}"
.Llocal: .asciz "local{i}"
.section .debug_line_str,"MS",@progbits,1
.Lfile: .asciz "same.cc"
.section .debug_probe,"",@progbits
.long .Lshared
.long .Lshared+135
.quad .Llocal
.long .Lfile
""")
        objs = [f"debug{i}.o" for i in range(3)]
        hashes = set()
        for opt, threads in (("--no-merge-debug-strings", 4), ("--merge-debug-strings", 1),
                             ("--merge-debug-strings", 8)):
            run(FLD, "-shared", *objs, opt, f"--thread-count={threads}", "--build-id=fast",
                "-o", "lib.so")
            strings = elf_section("lib.so", ".debug_str")
            lines = elf_section("lib.so", ".debug_line_str")
            refs = elf_section("lib.so", ".debug_probe")
            n = 3 if opt.startswith("--no-") else 1
            self.assertEqual(strings.count(b"shared-"), n)
            self.assertEqual(lines, b"same.cc\0" * n)
            for i, (start, middle, local, file) in enumerate(struct.iter_unpack("<IIQI", refs)):
                self.assertTrue(strings.startswith(b"shared-", start))
                self.assertEqual(middle, start + 135)
                self.assertTrue(strings.startswith(f"local{i}\0".encode(), local))
                self.assertTrue(lines.startswith(b"same.cc\0", file))
            if n == 1:
                hashes.add(hashlib.sha256(Path("lib.so").read_bytes()).digest())
        self.assertEqual(len(hashes), 1)

    def test_large_debug_string_offsets(self):
        # Deliberately vary the number of strings per input. A single string
        # also crosses several 256 KiB hash tiles and a streaming boundary.
        shared = b"shared-" + b"x" * (4 * 1024 * 1024 + 37)
        expected = {shared, b""}
        refs = []
        objs = []
        for i, count in enumerate((3, 9000, 31, 1, 45, 260, 64, 127, 128)):
            names = [f"unit-{i}-{n}".encode() for n in range(count)]
            names.extend(f"common-{n:05}".encode() for n in range(257))
            names.extend([b"\x01\x01after-zero", b"z" * 63, b"y" * 64, b"w" * 65])
            expected.update(names)
            blob = b"\0".join(names) + b"\0"
            start = len(blob)
            Path("payload").write_bytes(blob + shared + b"\0\0")
            compile_source(f"s{i}.S", f"""
.section .debug_str,"MS",@progbits,1
.Lpool: .incbin "payload"
.section .debug_probe,"",@progbits
.long .Lpool
.long .Lpool+{start}
.long .Lpool+{start + 262145}
.long .Lpool+{start + len(shared) + 1}
""")
            objs.append(f"s{i}.o")
            refs.append(names[0])
        digests = set()
        for threads, policy in ((1, "--no-fused-output"), (8, "--stream-threshold-mb=2"),
                                (4, "--no-reuse-output"), (8, "--no-direct-debug-strings"),
                                (0, "--no-pipeline-debug-strings"), (0, "--no-simd-debug-strings"),
                                (0, "--pipeline-debug-strings"), (0, "--no-verify-debug-strings")):
            args = [f"--thread-count={threads}"] if threads else []
            stats = run(FLD, "-shared", *objs, *args, policy,
                        "--perf", "--build-id=fast", "-o", "out")
            pool = elf_section("out", ".debug_str")
            direct = 0 if policy == "--no-direct-debug-strings" else len(pool)
            self.assertIn(f"merged / direct bytes: {len(pool)} / {direct}", stats)
            if policy == "--stream-threshold-mb=2":
                self.assertRegex(stats, r"fused / streaming\s*:\s*1 / 1")
            if policy == "--no-simd-debug-strings":
                self.assertRegex(stats, r"SIMD string bytes\s*:\s*0\b")
            else:
                self.assertRegex(stats, r"SIMD string bytes\s*:\s*[1-9]")
            if threads or policy == "--no-pipeline-debug-strings":
                self.assertRegex(stats, r"string pipeline\s*:\s*0\b")
            self.assertEqual(len(pool), sum(len(n) + 1 for n in expected))
            self.assertEqual(set(pool[:-1].split(b"\0")), expected)
            offsets = list(struct.iter_unpack("<IIII", elf_section("out", ".debug_probe")))
            self.assertEqual(len(offsets), len(refs))
            for name, (first, common, interior, empty) in zip(refs, offsets):
                self.assertTrue(pool.startswith(name + b"\0", first))
                self.assertTrue(pool.startswith(shared + b"\0", common))
                self.assertEqual(interior, common + 262145)
                self.assertEqual(pool[empty], 0)
            digests.add(hashlib.sha256(Path("out").read_bytes()).digest())
        self.assertEqual(len(digests), 1)

        # A file can contribute more than one .debug_str. The predicted list
        # then omits a section, so offsets must come from the final list.
        compile_source("extra.S", """
.section .debug_str,"MS",@progbits,1,unique,1
.Lone: .asciz "extra-one"
.section .debug_str,"MS",@progbits,1,unique,2
.Ltwo: .asciz "extra-two"
.section .debug_extra,"",@progbits
.long .Lone, .Ltwo
""")
        digests.clear()
        for flag in ("--pipeline-debug-strings", "--no-pipeline-debug-strings"):
            stats = run(FLD, "-shared", *objs, "extra.o", flag, "--perf",
                        "--build-id=fast", "-o", "out")
            if flag == "--pipeline-debug-strings" and "worker threads" in stats:
                workers = int(stats.split("worker threads", 1)[1].splitlines()[0].split(":")[1])
                if workers >= 4:
                    self.assertRegex(stats, r"string pipeline\s*:\s*1\b")
            pool = elf_section("out", ".debug_str")
            first, second = struct.unpack("<II", elf_section("out", ".debug_extra"))
            self.assertTrue(pool.startswith(b"extra-one\0", first))
            self.assertTrue(pool.startswith(b"extra-two\0", second))
            digests.add(hashlib.sha256(Path("out").read_bytes()).digest())
        self.assertEqual(len(digests), 1)

    def test_debug_string_copy_lengths(self):
        # Include every length around the fixed-size copies and their tails.
        expected = set()
        objs = []
        for i in range(12):
            names = [f"{i}-{n}-".encode().ljust(n - 1, b"x") for n in range(127, 515)]
            expected.update(names)
            Path("strings").write_bytes(b"\0".join(names) + b"\0")
            compile_source(f"p{i}.S", '.section .debug_str,"MS",@progbits,1\n.incbin "strings"\n')
            objs.append(f"p{i}.o")
        outputs = set()
        for opt in ("--direct-debug-strings", "--no-direct-debug-strings"):
            run(FLD, "-shared", *objs, opt, "--thread-count=8", "--build-id=fast", "-o", "out")
            data = elf_section("out", ".debug_str")
            self.assertEqual(len(data), sum(len(s) + 1 for s in expected))
            self.assertEqual(data[-1], 0)
            self.assertEqual(set(data[:-1].split(b"\0")), expected)
            outputs.add(hashlib.sha256(Path("out").read_bytes()).digest())
        self.assertEqual(len(outputs), 1)

    def test_concurrent_debug_string_publication(self):
        # Each worker ends after the same insertion. A losing candidate must
        # never survive as an extra string when the worker has no next input.
        Path("payload").write_bytes(b"Y" * 32767 + b"\0")
        objs = []
        for i in range(8):
            compile_source(f"duplicate{i}.S", """
.section .debug_str,"MS",@progbits,1
.incbin "payload"
""")
            objs.append(f"duplicate{i}.o")
        hashes = set()
        for n in (1, 2, 4, *([8] * 12)):
            run(FLD, "-shared", *objs, f"--thread-count={n}", "--build-id=fast", "-o", "out")
            self.assertEqual(elf_section("out", ".debug_str"), Path("payload").read_bytes())
            hashes.add(hashlib.sha256(Path("out").read_bytes()).digest())
        self.assertEqual(len(hashes), 1)

    def test_dense_debug_strings(self):
        # The sharded and concurrent implementations share a scratch limit.
        # A table of many empty strings should keep its original layout.
        for i in range(2):
            compile_source(f"dense{i}.S", """
.section .debug_str,"MS",@progbits,1
.zero 262144
""")
        for n in (1, 8):
            run(FLD, "-shared", "dense0.o", "dense1.o", f"--thread-count={n}", "-o", "out")
            self.assertEqual(len(elf_section("out", ".debug_str")), 524288)

    def test_allocated_debug_string_references(self):
        objs = []
        for i in range(8):
            compile_source(f"ref{i}.S", f"""
.section .debug_str,"MS",@progbits,1
.Lstr: .asciz "same"
.asciz "unit-{i}"
.section .rodata,"a",@progbits
.long .Lstr+5
.long .Lstr+7
""")
            objs.append(f"ref{i}.o")
        run(FLD, "-shared", *objs, "-o", "out")
        strings = elf_section("out", ".debug_str")
        offsets = list(struct.iter_unpack("<II", elf_section("out", ".rodata")))
        self.assertEqual(len(offsets), len(objs))
        for i, (start, interior) in enumerate(offsets):
            self.assertTrue(strings.startswith(f"unit-{i}".encode() + b"\0", start))
            self.assertEqual(interior, start + 2)

    def test_debug_tombstones(self):
        # Both translation units emit the same inline functions. Only one
        # copy survives COMDAT selection, but both contribute debug info.
        source = """
__attribute__((noinline)) inline int one(int i) { return i+1; }
__attribute__((noinline)) inline int two(int i) { return i*3; }
__attribute__((noinline)) inline int three(int i) { return i*4-1; }
"""
        for name in ("left", "right"):
            compile_source(f"{name}.cc", source + f"""
extern "C" int {name}(int i) {{ return one(i)+two(i)+three(i); }}
""", "-O1", "-gdwarf-4", "-ffunction-sections")
        args = [FLD, "-shared", "left.o", "right.o", "--build-id=fast", "-o", "lib.so"]
        run(*args)
        default = Path("lib.so").read_bytes()
        text = elf_section("lib.so", ".text")
        run("llvm-dwarfdump", "--verify", "lib.so")
        self.assertIn(struct.pack("<qq", -2, -2), elf_section("lib.so", ".debug_ranges"))
        run(*args, "--debug-tombstones", "--no-debug-tombstones")
        self.assertNotEqual(Path("lib.so").read_bytes(), default)
        self.assertNotIn(struct.pack("<qq", -2, -2), elf_section("lib.so", ".debug_ranges"))
        self.assertEqual(elf_section("lib.so", ".text"), text)
        for opts in (["--no-debug-tombstones", "--debug-tombstones"],
                     ["--no-mmap-relocs", "--no-simd-relocs"], ["--thread-count=1"]):
            run(*args, *opts)
            run("llvm-dwarfdump", "--verify", "lib.so")
            self.assertEqual(Path("lib.so").read_bytes(), default)

    def test_dwarf5_discarded_address(self):
        for name in ("left", "right"):
            compile_source(f"{name}.cc", f"""
__attribute__((noinline)) inline int shared(int x) {{ return x + 1; }}
extern "C" int {name}(int x) {{ return shared(x); }}
""", "-O1", "-gdwarf-5", "-ffunction-sections")
        args = [FLD, "-shared", "left.o", "right.o", "-o", "lib.so"]
        for opts in ([], ["--no-merge-debug-strings", "--no-simd-relocs"]):
            run(*args, *opts)
            run("llvm-dwarfdump", "--verify", "lib.so")
            marked = elf_section("lib.so", ".debug_addr")
            self.assertIn(struct.pack("<q", -1), marked)
            run(*args, *opts, "--no-debug-tombstones")
            old = elf_section("lib.so", ".debug_addr")
            self.assertEqual(len(old), len(marked))
            self.assertNotIn(struct.pack("<q", -1), old)

    def test_relocatable_comdat(self):
        compile_source("main.c", "extern int f(void); int main(void){return f()!=42;}")
        compile_source("group.S", """
.section .text.f,"axG",@progbits,f,comdat
.globl f
f: mov answer(%rip),%eax
ret
.section .rodata.f,"aG",@progbits,f,comdat
answer: .long 42
.section .note.GNU-stack,"",@progbits
""")
        run(FLD, "-r", "main.o", "group.o", "group.o", "-o", "partial.o")
        groups = run("readelf", "-g", "partial.o")
        self.assertEqual(groups.count("COMDAT"), 1)
        self.assertIn(".rela.text.f", groups)
        run(CC, "-fuse-ld=lld", "partial.o", "group.o", "-o", "app")
        run("./app")

    def test_local_signatures(self):
        for i in (1, 2):
            compile_source(f"item{i}.S", f"""
.section .rodata.item,"aG",@progbits,sig{i},comdat
.long {i}
""")
        run(FLD, "-r", "item1.o", "item2.o", "-o", "both.o")
        groups = run("readelf", "-g", "both.o")
        self.assertIn("sig1", groups)
        self.assertIn("sig2", groups)
        self.assertEqual(groups.count(".rodata.item"), 2)
        run("ld.lld", "-r", "both.o", "item1.o", "-o", "again.o")
        self.assertEqual(run("readelf", "-g", "again.o").count("COMDAT"), 2)

    def test_options(self):
        compile_source("undef.c", "extern int missing(void); int f(void){return missing();}")
        cmd = [FLD, "-shared", "undef.o", "-o", "lib.so"]
        run(*cmd)
        for flags in (["--no-undefined"], ["-z", "defs"], ["-zdefs"]):
            self.assertIn("missing", run(*cmd, *flags, fail=True))
        run(*cmd, "-z", "defs", "-z", "undefs")
        for flags in (["--unknown-option"], ["-z", "invented"], ["--compress-debug-sections=bogus"],
                      ["--build-id=bad"], ["--thread-count=wrong"], ["--compress-debug-sections=zstd:23"], ["--stream-threshold-mb=1"], ["--pop-state"], ["--hash-style=bad"],
                      ["--gdb-index"], ["--orphan-handling=warn"], ["--icf=bad"], ["-L"]):
            run(*cmd, *flags, fail=True)
        compile_source("weak.c", "extern int w(void) __attribute__((weak)); int f(void){return w ? w() : 0;}")
        run(FLD, "--no-undefined", "-shared", "weak.o", "-o", "weak.so")

    def test_compression(self):
        compile_source("debug.c", "int main(void){return 0;}\n" +
                       "".join(f"int item{i}={i};\n" for i in range(1024)), "-gdwarf-4")
        for mode in ("-r", "-shared"):
            for algo in ("none", "zlib", "zstd", "zlib:6", "zstd:3"):
                run(FLD, mode, "debug.o", "--compress-debug-sections=" + algo, "-o", algo)
                run("llvm-dwarfdump", "--verify", algo)
                if algo == "zlib":
                    raw, encoded = elf_section("none", ".debug_info"), elf_section("zlib", ".debug_info")
                    self.assertEqual(struct.unpack_from("<IIQ", encoded), (1, 0, len(raw)))
                    self.assertEqual(zlib.decompress(encoded[24:]), raw)
                if algo != "none":
                    self.assertLess(Path(algo).stat().st_size, Path("none").stat().st_size)
                    self.assertIn(" C ", next(line for line in run("readelf", "-WS", algo).splitlines()
                                               if " .debug_info " in line))

    def test_large_debug_compression(self):
        compile_source("payload.S", """
.section .debug_payload,"",@progbits
.ascii "first"
.zero 17825792
.ascii "last"
""")
        raw = elf_section("payload.o", ".debug_payload")
        for mode in ("-shared", "-r"):
            for strategy in ("--parallel-compression", "--no-parallel-compression"):
                run(FLD, mode, "payload.o", "--compress-debug-sections=zstd", strategy,
                    "--thread-count=4", "-o", "out")
                self.assertLess(Path("out").stat().st_size, len(raw) // 2)
                run("llvm-objcopy", "--decompress-debug-sections", "out", "unpacked")
                self.assertEqual(elf_section("unpacked", ".debug_payload"), raw)
                # With the modern zstd context API, damage to the checksum
                # itself must also cause the consumer to reject this frame.
                frame = elf_section("out", ".debug_payload")[24:]
                if frame[4] & 4:
                    damaged = bytearray(Path("out").read_bytes())
                    damaged[damaged.index(frame) + len(frame) - 1] ^= 1
                    Path("bad").write_bytes(damaged)
                    run("llvm-objcopy", "--decompress-debug-sections", "bad", "invalid", fail=True)

    def test_switches(self):
        compile_source("check.c", "int main(void){return 0;}", "-g")
        flags = ["lazy-dso", "mmap-relocs", "simd-relocs", "early-strip", "archive-prealloc",
                 "reuse-output", "stream-output", "fused-output", "merge-debug-strings",
                 "direct-debug-strings", "simd-debug-strings", "pipeline-debug-strings",
                 "parallel-compression", "debug-tombstones", "verify-debug-strings"]
        for prefix in ("", "no-"):
            run(CC, "--ld-path=" + FLD, "check.o", "-Wl,-S,--build-id=fast",
                *["-Wl,--" + prefix + name for name in flags], "-o", "app")
            run("./app")
            self.assertNotIn(".debug_info", run("readelf", "-WS", "app"))
            if not prefix:
                reference = Path("app").read_bytes()
                Path("app").write_bytes(b"\xa5" * len(reference))
                run(CC, "--ld-path=" + FLD, "check.o", "-Wl,-S,--build-id=fast", "-o", "app")
            self.assertEqual(hashlib.sha256(Path("app").read_bytes()).digest(),
                             hashlib.sha256(reference).digest())

    def test_immediate_exec(self):
        # Cross the 64 MiB shared-mapping cutoff. Do not retry ETXTBSY.
        compile_source("main.c", "int main(void){return 0;}")
        compile_source("large.S", """
.section .rodata,"a",@progbits
.zero 68157440
.section .note.GNU-stack,"",@progbits
""")
        for _ in range(8):
            run(CC, "--ld-path=" + FLD, "main.o", "large.o", "-Wl,--thread-count=8", "-o", "app")
            self.assertGreater(Path("app").stat().st_size, 64 * 1024 * 1024)
            run("./app")

    def test_reproducibility(self):
        objs = []
        for i in range(48):
            compile_source(f"f{i}.c", "".join(f"int x{i}_{j}={j};\n" for j in range(80)))
            objs.append(f"f{i}.o")
        for mode in ("-shared", "-r"):
            hashes = set()
            for threads in (1, 8, 4, 8):
                if Path("out").exists():
                    Path("out").write_bytes(b"\xa5" * Path("out").stat().st_size)
                run(FLD, mode, f"--thread-count={threads}", "--build-id=fast", *objs, "-o", "out")
                hashes.add(hashlib.sha256(Path("out").read_bytes()).digest())
            self.assertEqual(len(hashes), 1)


if __name__ == "__main__":
    unittest.main()
