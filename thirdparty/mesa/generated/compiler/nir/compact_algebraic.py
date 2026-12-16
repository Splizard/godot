#!/usr/bin/env python3
# compact_algebraic.py <file> <pass>...: writes Mesa's generated nir_opt_algebraic.c, which is 55 MB as it is generated,
# in fewer bytes and with the same contents, less the passes that are not named: numbers that repeat in a table become
# one range ([first ... last] = number), the others go many to a line, and the values that the passes search for and
# replace with go one to a line, without the comments on where each is from.
#
# What is in generated/ was made with: compact_algebraic.py nir_opt_algebraic.c nir_opt_algebraic nir_opt_algebraic_late
import re
import sys


def table(body):
    numbers = [n for n in re.split(r"[\s,]+", re.sub(r"/\*.*?\*/", "", body, flags=re.S)) if n]
    out, line, at = [], "", 0
    ranged = False
    while at < len(numbers):
        end = at
        while end < len(numbers) and numbers[end] == numbers[at]:
            end += 1
        if end - at >= 8:
            items = ["[%d ... %d] = %s," % (at, end - 1, numbers[at])]
        else:
            items = [n + "," for n in numbers[at:end]]
        for item in items:
            if line and len(line) + len(item) + 1 > 118:
                out.append(line)
                line = ""
            line += (" " if line else "") + item
        at = end
    out.append(line)
    return "\n" + "\n".join("      " + l for l in out) + "\n   "


path, passes = sys.argv[1], sys.argv[2:]
with open(path) as f:
    text = f.read()
parts = re.split(r"(?m)^(?=/\* What follows is NIR algebraic transform code)", text)
text = parts[0] + "".join(p for p in parts[1:] if re.search(r"(?m)^bool\n(\w+)\(", p).group(1) in passes)
text = re.sub(r"((?:\(const uint16_t ?\[\]\) ?|uint16_t \w+\[\] = )\{)([\s\d,]+?)(\})",
              lambda m: m.group(1) + table(m.group(2)) + m.group(3) if m.group(2).count(",") > 16 else m.group(0), text)
text = re.sub(r"(?m)^   /\*.* in the cache \*/\n", "", text)
text = re.sub(r"(?ms)^   \{ \.(?:variable|constant|expression) = \{.*?^   \} \},$",
              lambda m: "   " + " ".join(m.group(0).split()), text)
text = re.sub(r"\n\n\n+", "\n\n", text)
with open(path, "w") as f:
    f.write(text)
