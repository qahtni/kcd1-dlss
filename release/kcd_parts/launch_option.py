# KCD1 mods: Steam launch option for Kingdom Come: Deliverance (app 379430).
#   python3 -I launch_option.py add|remove|suggest|check|conflict LOCALCONFIG.vdf...
# add     puts WINEDLLOVERRIDES="version=n,b" in front of the launch options (merged into an
#         existing WINEDLLOVERRIDES), so Proton loads version.dll from the game folder.
# remove  takes exactly that entry out again.
# suggest only prints what the launch options should be (read-only; nothing + exit 1 = cannot tell). With several commands
#         (cd /tmp && gamemoderun %command%) add leaves them alone, but suggest shows the whole line with the entry in the right place.
# check   read-only: exit 0 = set for every file, 3 = set for none, 1 = some.
# conflict read-only: exit 0 = the account in use gives version.dll another setting. That wins over the Proton prefix.
# An account that has never used Steam games has no "apps" block: it is passed over and counts for nothing.
# Steam must be closed for add/remove: it rewrites localconfig.vdf when it exits.
# Only the one LaunchOptions value changes; the rest of the file stays byte for byte.
# Backup: localconfig.vdf.<mod>-backup. Exit 0 = done for the first file that counts (the
# newest: the account in use), 1 = not.
import os, re, shutil, sys

APP = "379430"
ENTRY = "version=n,b"
PATH = ["UserLocalConfigStore", "Software", "Valve", "Steam", "apps"]
WDO = re.compile(r'(^|\s)WINEDLLOVERRIDES=(?:"([^"]*)"|\'([^\']*)\'|([^\s"\']*))')


def unesc(raw):
    out, i = [], 0
    while i < len(raw):
        c = raw[i]
        if c == "\\" and i + 1 < len(raw):
            n = raw[i + 1]
            out.append({"n": "\n", "t": "\t", "\\": "\\", '"': '"'}.get(n, c + n))
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def esc(s):
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\t", "\\t")


def tokens(s):
    i, n = 0, len(s)
    while i < n:
        c = s[i]
        if c in " \t\r\n\ufeff":
            i += 1
        elif s.startswith("//", i):
            j = s.find("\n", i)
            i = n if j < 0 else j
        elif c in "{}":
            yield c, None, i, i + 1
            i += 1
        elif c == '"':
            j = i + 1
            while j < n and s[j] != '"':
                j += 2 if s[j] == "\\" else 1
            if j >= n:
                raise ValueError("unterminated text at byte %d" % i)
            yield "s", unesc(s[i + 1:j]), i, j + 1
            i = j + 1
        else:
            raise ValueError("unexpected text at byte %d" % i)


class Node:
    def __init__(self, key, kpos):
        self.key, self.kpos = key, kpos
        self.value = None      # text value, or list of child Nodes for a block
        self.vpos = None       # (start, end) of the quoted value, or of the { } block


def parse(s):
    toks = list(tokens(s))
    pos = 0

    def items(inner):
        nonlocal pos
        out = []
        while True:
            if pos >= len(toks):
                if inner:
                    raise ValueError("missing }")
                return out, None
            kind, val, a, b = toks[pos]
            if kind == "}":
                if not inner:
                    raise ValueError("extra } at byte %d" % a)
                pos += 1
                return out, a
            if kind != "s" or pos + 1 >= len(toks):
                raise ValueError("bad layout at byte %d" % a)
            node = Node(val, a)
            pos += 1
            kind2, val2, a2, b2 = toks[pos]
            if kind2 == "s":
                node.value, node.vpos = val2, (a2, b2)
                pos += 1
            elif kind2 == "{":
                pos += 1
                node.value, close = items(True)
                node.vpos = (a2, close + 1)
            else:
                raise ValueError("bad layout at byte %d" % a2)
            out.append(node)

    return items(False)[0]


def child(nodes, key):
    for n in nodes:
        if isinstance(n.value, list) and n.key.lower() == key.lower():
            return n
    return None


def find_opts(s):
    """-> (apps block node or None, app block node or None, LaunchOptions node or None)"""
    nodes, node = parse(s), None
    for k in PATH:
        node = child(nodes, k)
        if node is None:
            return None, None, None
        nodes = node.value
    app = child(nodes, APP)
    if app is None:
        return node, None, None
    for n in app.value:
        if not isinstance(n.value, list) and n.key.lower() == "launchoptions":
            return node, app, n
    return node, app, None


def wdo_matches(v):
    cmd = v.find("%command%")  # after %command% it is a game argument, not a variable
    return [m for m in WDO.finditer(v) if cmd < 0 or m.start() < cmd]


def entries_of(m):
    val = next(g for g in (m.group(2), m.group(3), m.group(4)) if g is not None)
    return [e for e in val.split(";") if e.strip()]


def version_entry(entries):
    """-> (entry that names version.dll or None, True = it lets version.dll load from the game folder)"""
    for e in reversed(entries):
        dlls, _, how = e.partition("=")
        if "version" in [d.strip().lower() for d in dlls.split(",")]:
            return e, how.split(",")[0].strip().lower() in ("n", "native")
    return None, False


def odd(v):
    """right for the shell, too unusual to edit: something glued to a value, as in WINEDLLOVERRIDES=dinput8="n,b", or the
    variable inside other quotes, as in bash -c "export WINEDLLOVERRIDES=dxgi=n && %command%" and env "WINEDLLOVERRIDES=dxgi=n" """
    ms, cmd = wdo_matches(v), v.find("%command%")
    return (any(v[m.end():m.end() + 1].strip() or quoted(v[:m.start()]) for m in ms)
            or (v if cmd < 0 else v[:cmd]).count("WINEDLLOVERRIDES") != len(ms))


def odd_version(v):
    """what the last WINEDLLOVERRIDES of odd options does with version.dll: True = from the game folder, False = not, None = not named"""
    ms = re.findall(r"\bversion\b[\w,*]*=[\"']?(\w*)", v[:v.find("%command%")].rpartition("WINEDLLOVERRIDES")[2], re.I)
    return ms[-1].lower() in ("n", "native") if ms else None


def quoted(s):
    """does s end inside an open quote?"""
    q, i = "", 0
    while i < len(s):
        c = s[i]
        if c == "\\" and q != "'":
            i += 1
        elif q:
            q = "" if c == q else q
        elif c in "\"'":
            q = c
        i += 1
    return bool(q)


def chained(v):
    """Where the command that holds %command% begins, when more than one stands there: cd /tmp && gamemoderun %command%, or
    if true; then %command%; fi. A variable in front of everything would go to the wrong one. 0 = one command only."""
    q, i, start, sub, end = "", 0, 0, 0, v.find("%command%")
    while i < end:
        c = v[i]
        if c == "\\" and q != "'":
            i += 1
        elif q:
            q = "" if c == q else q
        elif c in "\"'`":
            q = c
        elif c == "(" and (sub or v[i - 1:i] == "$"):
            sub += 1               # $( ) has its own commands
        elif c == ")" and sub:
            sub -= 1
        elif not sub and (c in ";|\n(" or (c == "&" and v[i - 1:i] not in (">", "<") and v[i + 1:i + 2] != ">")):
            start = i + 1
        i += 1
    if not start and re.match(r"\s*(if|while|until|time|!|\{)\s", v[:max(end, 0)]):
        start = 1
    return start


def reaches(v, m):
    """does this WINEDLLOVERRIDES get to %command%?"""
    at = chained(v)
    return not at or m.start() >= at - 1 or re.search(r"(^|[;&|\n])\s*export(\s+\w+=\S*)*\s*$", v[:m.end(1)]) is not None


def add_value(v, force=False):
    """-> (new value, state) state: added / already / other / odd"""
    ms = wdo_matches(v)
    if chained(v) and not (ms and reaches(v, ms[-1])):   # in front it would go to another command than the game's
        return (v.replace("%command%", "env WINEDLLOVERRIDES=" + ENTRY + " %command%", 1), "added") if force else (v, "odd")
    if odd(v):
        how = odd_version(v)   # not edited, but it may be clear what it does
        return v, "odd" if how is None or force or "%command%" not in v else "already" if how else "other"
    if ms:
        m = ms[-1]             # with more than one the shell uses the last
        ent = entries_of(m)
        cur, good = version_entry(ent)
        if cur is not None and not good and not force:
            return v, "other"
        if good and "%command%" in v:
            return v, "already"
        if cur is None:
            ent = ent + [ENTRY]
        elif not good:
            rest = [d.strip() for d in cur.partition("=")[0].split(",") if d.strip().lower() != "version"]
            ent = [e for e in ent if e is not cur] + ([",".join(rest) + "=" + cur.partition("=")[2]] if rest else []) + [ENTRY]
        new = 'WINEDLLOVERRIDES="' + ";".join(ent) + '"'
        if "%command%" in v:
            return v[:m.start()] + m.group(1) + new + v[m.end():], "added"
        rest = " ".join((v[:m.start()] + " " + v[m.end():]).split(" ")).strip()
        return new + " %command%" + (" " + rest if rest else ""), "added"    # without %command% Steam hands all of it to the game as text
    pre = 'WINEDLLOVERRIDES="%s" ' % ENTRY
    if "%command%" in v:
        return pre + v.lstrip(), "added"
    rest = v.strip()
    return pre + "%command%" + (" " + rest if rest else ""), "added"


def remove_value(v):
    for m in [] if odd(v) else reversed(wdo_matches(v)):
        v = remove_one(v, m)
    return v


def remove_one(v, m):
    ent = entries_of(m)
    keep = [e for e in ent if e.strip() != ENTRY]
    if len(keep) == len(ent):
        return v
    if keep:
        new = v[:m.start()] + m.group(1) + 'WINEDLLOVERRIDES="' + ";".join(keep) + '"' + v[m.end():]
    else:
        tail = v[m.end():]
        new = v[:m.start()] + m.group(1) + tail.lstrip()
        if not v[:m.start()]:
            new = new.lstrip()
    s = new.strip()
    if s == "%command%":
        return ""
    if s.startswith("%command% ") and not re.search(r"[;&|<>\n]", s) and not new[:new.find("%command%")].strip():
        return s[len("%command% "):].lstrip()
    return new


def line_bounds(s, a):
    ls = s.rfind("\n", 0, a) + 1
    le = s.find("\n", a)
    return ls, (len(s) if le < 0 else le + 1)


def read(path):
    with open(path, encoding="utf-8", errors="surrogateescape", newline="") as f:   # a damaged letter stays as it is
        return f.read()


def edit(path, mode):
    """-> (True = done, False = not, None = this account does not count), text"""
    s = read(path)
    nl = "\r\n" if "\r\n" in s else "\n"
    apps, app, lo = find_opts(s)
    if apps is None:
        return None, "no games in this account's settings, left alone"
    old = lo.value if lo else ""
    if mode == "remove":
        new = remove_value(old)
        if ENTRY in old and odd(old):
            return False, "the launch options are written in a way this script cannot edit, left alone: " + old
        if lo is None or new == old:
            return True, "not set"
        if new == "":
            ls, le = line_bounds(s, lo.kpos)
            if s[ls:lo.kpos].strip() == "" and s[lo.vpos[1]:le].strip() == "":
                out = s[:ls] + s[le:]
            else:
                out = s[:lo.vpos[0]] + '""' + s[lo.vpos[1]:]
        else:
            out = s[:lo.vpos[0]] + '"' + esc(new) + '"' + s[lo.vpos[1]:]
        state = "removed"
    else:
        new, state = add_value(old, mode == "suggest")
        if mode == "suggest":
            return state != "odd", new
        if state == "already":
            return True, "already set"
        if state == "odd":
            return False, "the launch options are written in a way this script cannot edit, left alone: " + old
        if state == "other":
            return False, "the launch options already give version.dll a different setting, left alone: " + old
        if lo is not None:
            out = s[:lo.vpos[0]] + '"' + esc(new) + '"' + s[lo.vpos[1]:]
        elif app is not None:
            close = app.vpos[1] - 1
            ls, _ = line_bounds(s, close)
            ind = s[ls:close] if s[ls:close].strip() == "" else ""
            out = s[:ls] + ind + '\t"LaunchOptions"\t\t"' + esc(new) + '"' + nl + s[ls:]
        else:
            close = apps.vpos[1] - 1
            ls, _ = line_bounds(s, close)
            ind = s[ls:close] if s[ls:close].strip() == "" else ""
            out = (s[:ls] + ind + '\t"' + APP + '"' + nl + ind + "\t{" + nl + ind + '\t\t"LaunchOptions"\t\t"'
                   + esc(new) + '"' + nl + ind + "\t}" + nl + s[ls:])
    # check the result before it replaces the file
    _, _, lo2 = find_opts(out)
    got = lo2.value if lo2 else ""
    if got != new:
        return False, "edit check failed, file left alone"
    shutil.copy2(path, path + "." + KCD_MOD + "-backup")
    tmp = path + "." + KCD_MOD + "-tmp"
    with open(tmp, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
        f.write(out)
        f.flush()
        os.fsync(f.fileno())
    shutil.copymode(path, tmp)
    os.replace(tmp, path)
    return True, state


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "check":
        got, there = [], False      # there: our entry, in options that this script does not edit
        for p in sys.argv[2:]:
            try:
                apps, _, lo = find_opts(read(p))
                if apps is not None:
                    got.append(lo is not None and add_value(lo.value)[1] == "already")
                    there = there or (lo is not None and ENTRY in lo.value and odd(lo.value))
            except (OSError, ValueError, UnicodeDecodeError):
                got.append(False)
        return 3 if not any(got) and not there else 0 if all(got) else 1
    if len(sys.argv) >= 3 and sys.argv[1] == "conflict":
        for p in sys.argv[2:]:
            try:
                apps, _, lo = find_opts(read(p))
            except (OSError, ValueError, UnicodeDecodeError):
                return 1
            if apps is not None:
                return 0 if lo is not None and add_value(lo.value)[1] == "other" else 1
        return 1
    if len(sys.argv) < 3 or sys.argv[1] not in ("add", "remove", "suggest"):
        print("usage: launch_option.py add|remove|suggest|check|conflict localconfig.vdf...")
        return 2
    ok = None
    for p in sys.argv[2:]:
        try:
            good, msg = edit(p, sys.argv[1])
        except (OSError, ValueError, UnicodeDecodeError) as e:
            good, msg = False, "could not read or write it (%s), left alone" % e
        user = os.path.basename(os.path.dirname(os.path.dirname(os.path.abspath(p))))
        if sys.argv[1] == "suggest":
            if good:
                print(msg)
                return 0
            if good is False:
                return 1
            continue
        print("  Steam user %s: %s" % (user, msg.encode("utf-8", "replace").decode("utf-8")))
        if ok is None or (sys.argv[1] == "remove" and good is False):   # adding: the account in use counts; removing: every one
            ok = good
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
