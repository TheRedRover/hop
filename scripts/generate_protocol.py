"""Generate C++ message types from HOP CDDL."""

import re
import sys
from pathlib import Path
from string import Template


def read_message_codes(schema: str) -> dict[str, int]:
    """Read declarations such as TYPE-GET-RESULT = 5 as GetResult: 5."""
    codes = {}

    # Only TYPE- declarations define enum values. Ignore inline CDDL comments.
    for line in schema.splitlines():
        rule = line.partition(";")[0].strip()
        if not rule.startswith("TYPE-"):
            continue

        key, _, value = rule.partition("=")
        words = key.strip().removeprefix("TYPE-").split("-")

        if not all(re.fullmatch("[A-Z]+", word) for word in words):
            raise ValueError(f"Invalid message name: {rule}")
        if not re.fullmatch("[0-9]+", value.strip()):
            raise ValueError(f"Expected a decimal message code: {rule}")

        name = "".join(word.title() for word in words)
        code = int(value)

        # MessageType uses uint8_t and reserves zero for an invalid code.
        if not 1 <= code <= 255:
            raise ValueError(f"Message code outside 1..255: {rule}")
        if name in codes or code in codes.values():
            raise ValueError(f"Duplicate message name or code: {rule}")

        codes[name] = code

    if not codes:
        raise ValueError("No message types found")

    return codes


def render_header(codes: dict[str, int]) -> str:
    """Fill the enum and both switches in the C++ template."""
    members = []
    cases = []
    names = []

    # Keep the enum and both switches in schema order for predictable diffs.
    for name, code in codes.items():
        case = f"        case MessageType::{name}:"
        members.append(f"    {name} = 0x{code:02X}")

        # The parser shares one return statement. Each name needs its own.
        cases.append(case)
        names.append(case)
        names.append(f'            return "{name}";')

    path = Path(__file__).with_name("message_type.hpp.in")
    template = Template(path.read_text(encoding="utf-8"))

    return template.substitute(
        members=",\n".join(members),
        cases="\n".join(cases),
        names="\n".join(names),
    )


if __name__ == "__main__":
    source, header_path = map(Path, sys.argv[1:])

    codes = read_message_codes(source.read_text(encoding="utf-8"))
    header_path.write_text(render_header(codes), encoding="utf-8")
