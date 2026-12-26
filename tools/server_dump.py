"""The server's database dump, read as text: no database has to be running. For the generators here
(generate-spell-texts.py, generate-quest-index.py)."""

import io
import re
import sys
import zipfile
from pathlib import Path

SERVER = Path(__file__).resolve().parent.parent.parent / "my-eqmac-server"  # its repo, next to this one
DUMP = SERVER / "server/utils/sql/database_full/alkabor_latest.zip"

TOKEN = re.compile(
    r"'((?:[^'\\]|\\.|'')*)'"  # a quoted string, with \' or '' for a quote in it
    r"|([^,()';\s]+)"  # a number or NULL
    r"|([()])"  # a row's start and end
)


def open_dump(path):
    """The dump as lines of text, and its name. The zip has several .sql files: the biggest is the one
    with the world in it, the others are the login, player and system tables."""
    if path.suffix != ".zip":
        return path.open(encoding="latin-1"), path.name
    archive = zipfile.ZipFile(path)
    biggest = max((f for f in archive.infolist() if f.filename.endswith(".sql")), key=lambda f: f.file_size)
    return io.TextIOWrapper(archive.open(biggest), encoding="latin-1"), Path(biggest.filename).name


def read_tables(dump, wanted):
    """{table: [{column: text}]}, from the CREATE TABLE lines (which columns there are, so one that's
    added can't shift ours) and the INSERT lines (mysqldump puts each on one line, with many rows)."""
    columns = {}
    rows = {table: [] for table in wanted}
    creating = None
    for line in dump:
        if match := re.match(r"CREATE TABLE `(\w+)`", line):
            creating = match.group(1)
            columns[creating] = []
        elif creating and (match := re.match(r"\s+`(\w+)` ", line)):
            columns[creating].append(match.group(1))
        elif line.startswith(")"):
            creating = None
        elif (match := re.match(r"INSERT INTO `(\w+)` VALUES ", line)) and match.group(1) in wanted:
            table = match.group(1)
            keep = [(columns[table].index(name), name) for name in wanted[table]]
            row = []
            for token in TOKEN.finditer(line, match.end()):
                string, bare, bracket = token.groups()
                if bracket == "(":
                    row = []
                elif bracket == ")":
                    if len(row) != len(columns[table]):
                        sys.exit(f"{table}: a row of {len(row)} values for {len(columns[table])} columns")
                    rows[table].append({name: row[i] for i, name in keep})
                elif string is not None:
                    row.append(re.sub(r"\\(.)|'(')", lambda m: m.group(1) or m.group(2), string))
                else:
                    row.append("" if bare == "NULL" else bare)
    for table in wanted:
        if not rows[table]:
            sys.exit(f"The dump has no rows for `{table}`")
    return rows
