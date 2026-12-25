"""Validate synthetic CBOR messages against the HOP v1 schema."""

import sys
import unittest
from pathlib import Path

from cddl_verifier import validate

# Consume the schema path supplied by CTest before unittest parses its arguments.
SCHEMA = Path(sys.argv.pop(1)).read_text(encoding="utf-8")


class MessageSchema(unittest.TestCase):
    def check_message(self, hex_data, expected):
        result = validate(SCHEMA, bytes.fromhex(hex_data), root_type="message")
        self.assertEqual(result.valid, expected, (hex_data, result.diagnostics))

    def test_examples(self):
        # Validate the Configure example directly from the published schema.
        self.check_message(SCHEMA.split("; CBOR:")[1].splitlines()[0], True)

        # Handwritten vectors keep this check independent of the generated encoder.
        for message in (
            "a1 00 a3 0001 0102 0201",  # Accepted
            "a2 00 a3 0001 0103 0201 01 a1 0018ff",  # Unknown progress stage
            "a2 00 a3 0001 0104 0201 01 a1 00f5",  # Success
            "a2 00 a3 0001 0104 0201 01 a2 00f4 0101",  # Failure with reason
            "a1 00 a2 0001 0105",  # GetStatus
            "a1 00 a3 0001 0106 0201",  # Acknowledge
            "a2 00 a3 0001 0107 0201 01 a1 0001",  # Error
            "a1 00 a2 0001 0108",  # Idle
        ):
            with self.subTest(message=message):
                self.check_message(message, True)

    def test_invalid_messages(self):
        for message in (
            "a2 00 a3 0001 0104 0201 01 a2 00f5 0101",  # Success with reason
            "a2 00 a3 0001 0104 0201 01 a1 00f4",  # Failure without reason
            "a2 00 a3 0001 0103 0201 01 a1 00f5",  # Boolean stage
            "a1 00 a3 0001 0101 0201",  # Missing Configure body
            "a1 00 a3 0002 0102 0201",  # Unknown version
            "a1 00 a3 0001 0105 0201",  # GetStatus with an attempt ID
            "a1 00 a3 0001 0108 0201",  # Idle with an attempt ID
            "a1 00 a3 0001 0109 0201",  # Unknown message type
        ):
            with self.subTest(message=message):
                self.check_message(message, False)


if __name__ == "__main__":
    unittest.main()
