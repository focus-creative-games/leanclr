"""IR format invariants and reproducibility: python -m unittest discover -s src/generator."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

import opcode_spec_parser as parser
from gen_low_level_opcodes import generate_includes, order_handlers

HERE = Path(__file__).resolve().parent
INTERP = HERE.parent / "runtime/interp"


class OpcodeTests(unittest.TestCase):
    def test_priority_orders_codes_and_tables(self):
        spec = """<llopcodes>
            <opcode name="Missing"/>
            <opcode name="Last" priority="10001"/>
            <opcode name="Blank" priority="  "/>
            <opcode name="Explicit" priority="10000"/>
            <opcode name="Z" priority="2"/>
            <opcode name="A_L" priority="2"/>
            <opcode name="Zero" priority="0"/>
            <opcode name="First" priority="-1"/>
            <opcode name="Empty" priority=""/>
        </llopcodes>"""
        ops = parser.parse_low_level_opcodes(ET.fromstring(spec))
        names = ["First", "Zero", "Z", "ALarge", "Missing", "Blank", "Explicit", "Empty", "Last"]
        self.assertEqual([(op.code, op.name) for op in ops], list(enumerate(names)))
        self.assertEqual([op.priority for op in ops], [-1, 0, 2, 2, 10000, 10000, 10000, 10000, 10001])
        with tempfile.TemporaryDirectory() as temp:
            generate_includes(ops, temp)

            def read(name):
                return (Path(temp) / name).read_text(encoding="utf-8")

            self.assertEqual(re.findall(r"(\w+) = (\d+),", read("ll_opcodes_defs.inc")),
                             [(name, str(code)) for code, name in enumerate(names)])
            self.assertEqual(re.findall(r"&&LABEL_(\w+),", read("interpreter_dispatch.inc")), names)
            self.assertEqual(re.findall(r"sizeof\((\w+)\),", read("ll_opcodes_impl.inc")), names)

    def test_invalid_priority_identifies_opcode(self):
        with self.assertRaisesRegex(ValueError, "Invalid priority .*Bad"):
            parser.parse_low_level_opcodes(ET.fromstring(
                '<llopcodes><opcode name="Bad" priority="1.5"/></llopcodes>'))

    def test_handler_reordering_preserves_comments_and_rejects_incomplete_input(self):
        ops = parser.parse_low_level_opcodes(ET.fromstring(
            '<llopcodes><opcode name="A"/><opcode name="B" priority="0"/></llopcodes>'))
        header = "// Cases\n\n"
        a = "LEANCLR_CASE_BEGIN(A)\n{}\nLEANCLR_CASE_END()\n"
        b = "// About B\nLEANCLR_CASE_BEGIN_LITE(B)\n{}\nLEANCLR_CASE_END_LITE()\n"
        self.assertEqual(order_handlers(ops, header + a + "\n" + b), header + b + "\n" + a)
        for body in (a, a + b + a, a + b.split("LEANCLR_CASE_END")[0]):
            with self.assertRaises(ValueError):
                order_handlers(ops, header + body)

    def test_single_opcode_space_and_dispatch_coverage(self):
        ops = parser.parse_low_level_opcode_file(HERE / "ll-opcodes.xml")
        self.assertGreater(len(ops), 256)
        self.assertEqual([op.code for op in ops], list(range(len(ops))))
        self.assertFalse(any(op.name.endswith("Short") for op in ops))
        cases = re.findall(r"^[ \t]*LEANCLR_CASE_BEGIN(?:_LITE)?\((\w+)\)",
                           (INTERP / "interpreter_handlers.inc").read_text(), re.M)
        self.assertEqual(cases, [op.name for op in ops])
        source = (INTERP / "interpreter_handlers.inc").read_text(encoding="utf-8")
        self.assertEqual(order_handlers(ops, order_handlers(ops[::-1], source)), source)
        # Parsing twice must not consume a process-global opcode allocator.
        again = parser.parse_low_level_opcode_file(HERE / "ll-opcodes.xml")
        self.assertEqual([op.code for op in ops], [op.code for op in again])

    def test_operand_widths_and_direct_parameters(self):
        ops = {op.name: op for op in parser.parse_low_level_opcode_file(HERE / "ll-opcodes.xml")}
        self.assertEqual({p.name: p.type for p in ops["Switch"].params
                          if not p.name.startswith("__")}, {"index": "u16", "num_targets": "u32"})
        self.assertEqual(next(p.type for p in ops["Br"].params if p.name == "target_offset"), "i32")
        self.assertEqual(next(p.type for p in ops["InitLocals"].params if p.name == "offset"), "u16")
        for op in ops.values():
            offset = 2
            for param in op.params:
                size = parser.get_type_size(param.type)
                self.assertEqual(offset % size, 0, (op.name, param.name))
                offset += size
            self.assertEqual(offset % 4, 0, op.name)

    def test_reject_short_variants_and_duplicate_names(self):
        for spec in ['<llopcodes><opcode name="Nop_S"/></llopcodes>',
                     '<llopcodes><opcode name="Nop"/><opcode name="Nop"/></llopcodes>']:
            with self.assertRaises(ValueError):
                parser.parse_low_level_opcodes(ET.fromstring(spec))

    def test_checked_in_generation_is_reproducible(self):
        with tempfile.TemporaryDirectory() as temp:
            command = [sys.executable, str(HERE / "gen_low_level_opcodes.py"),
                       str(HERE / "ll-opcodes.xml"), temp]
            subprocess.run(command, check=True)
            outputs = sorted(Path(temp).glob("*.inc"))
            checked_in = INTERP / "generated"
            self.assertEqual({p.name for p in outputs}, {p.name for p in checked_in.glob("*.inc")})
            for output in outputs:
                # Git may check text out as CRLF on Windows.
                self.assertEqual(output.read_text(encoding="utf-8"),
                                 (checked_in / output.name).read_text(encoding="utf-8"), output.name)
            first = [output.read_bytes() for output in outputs]
            timestamps = [output.stat().st_mtime_ns for output in outputs]
            subprocess.run(command, check=True)
            self.assertEqual(first, [output.read_bytes() for output in outputs])
            self.assertEqual(timestamps, [output.stat().st_mtime_ns for output in outputs])


if __name__ == "__main__":
    unittest.main()
