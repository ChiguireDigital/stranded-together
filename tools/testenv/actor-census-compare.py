"""Actor census (roadmap G28; docs/debug-actions.md "Actor census"): the match rates of the host's and the guest's census.

    python -I tools/testenv/actor-census-compare.py <run folder> [--tol 2.0] [--list N]
    python -I tools/testenv/actor-census-compare.py --logs <host log> <guest log> [--tol 2.0] [--list N]
    python -I tools/testenv/actor-census-compare.py --self-test

Reads <run>/game/stranded_together.log (the host) and <run>/guest/game/stranded_together.log (the guest), takes the
"[census] tag=T bot|cart|cargo NNN ... key K at (x, y, z) ..." item lines of each `actor_census` tag and the per-kind summary
lines ("[census] tag=T bots N (...), crc 0x...") and prints per tag and kind:
  - the counts on both games, matched exact (the same key; a multiset: two pieces of one code on one spot count twice),
    matched within --tol metres (keys of a place on the 1 m grid only: "p:<class>@x,y,z" bots / carts with no locator GUID,
    "c:<code>@x,y,z" cargo not held; the same class or code, nearest pairs first: a piece on a grid edge rounds differently),
    the rate = matched / the larger count (100 % when both are empty), and whether the two CRCs are the same;
  - for bots and carts matched by GUID, the place difference p50 / max (metres);
  - with --list N, up to N keys found on one game only.
The keys never contain an actor id (ids differ between two loads of one save). Read only; no game. Exit 1 when the two
logs share no census tag (or with --self-test, when a check fails).
"""
import math
import re
import sys

ITEM = re.compile(r"\[census\] tag=(-?\d+) (bot|cart|cargo) \d+ .*? key (\S+) at \((-?[0-9.]+), (-?[0-9.]+), (-?[0-9.]+)\)")
HOLDER = re.compile(r" held (\d+) holder ")
SUMMARY = re.compile(r"\[census\] tag=(-?\d+) (bots|carts|cargo) (\d+) \(.*\), crc 0x([0-9A-F]{8})")
KINDS = ("bot", "cart", "cargo")
PLURAL = {"bots": "bot", "carts": "cart", "cargo": "cargo"}


def read_lines(lines):
    """{tag: {kind: [(key, (x, y, z))]}}, {tag: {kind: (count, crc)}}"""
    items, sums = {}, {}
    for line in lines:
        m = ITEM.search(line)
        if m:
            tag, kind = int(m.group(1)), m.group(2)
            pos = (float(m.group(4)), float(m.group(5)), float(m.group(6)))
            h = HOLDER.search(line, m.end())
            items.setdefault(tag, {}).setdefault(kind, []).append((m.group(3), pos, int(h.group(1)) if h else None))
            continue
        m = SUMMARY.search(line)
        if m:
            sums.setdefault(int(m.group(1)), {})[PLURAL[m.group(2)]] = (int(m.group(3)), m.group(4))
    return items, sums


def read(path):
    with open(path, "rb") as f:
        return read_lines(raw.decode("utf-8", "replace") for raw in f)


def near_group(key):
    """The group a place-keyed item may match within the tolerance (class or code), or None (exact keys only)."""
    if key.startswith("p:") and not key.endswith("@?"):
        return "p:" + key[2:].split("@", 1)[0]
    if key.startswith("c:") and "@" in key and not key.endswith("@?"):
        return "c:" + key[2:].split("@", 1)[0]
    return None


def match(a, b, tol):
    """a, b: [(key, pos, ...)]. Returns (exact, near, left_a, left_b, guid_pairs) with left_* the unmatched items and
    guid_pairs the place differences of the pairs matched by a GUID key."""
    by_key = {}
    for x in b:
        by_key.setdefault(x[0], []).append(x)
    exact, left_a, guid_d = 0, [], []
    for x in a:
        lst = by_key.get(x[0])
        if lst:
            y = lst.pop()
            exact += 1
            if x[0].startswith("g:"):
                guid_d.append(math.dist(x[1], y[1]))
        else:
            left_a.append(x)
    left_b = [y for lst in by_key.values() for y in lst]
    pairs = []
    for i, (ka, pa, *_) in enumerate(left_a):
        ga = near_group(ka)
        if ga is None:
            continue
        for j, (kb, pb, *_) in enumerate(left_b):
            if near_group(kb) == ga:
                d = math.dist(pa, pb)
                if d <= tol:
                    pairs.append((d, i, j))
    pairs.sort()
    used_a, used_b = set(), set()
    for d, i, j in pairs:
        if i in used_a or j in used_b:
            continue
        used_a.add(i)
        used_b.add(j)
    rest_a = [x for i, x in enumerate(left_a) if i not in used_a]
    rest_b = [x for j, x in enumerate(left_b) if j not in used_b]
    return exact, len(used_a), rest_a, rest_b, guid_d


def pct(v, p):
    if not v:
        return 0.0
    v = sorted(v)
    r = p * (len(v) - 1)
    i = int(r)
    return v[i] + (v[i + 1] - v[i]) * (r - i) if i + 1 < len(v) else v[i]


def report(host, guest, tol=2.0, list_n=0, out=print):
    (hi, hs), (gi, gs) = host, guest
    shared = sorted(set(hi) & set(gi) | (set(hs) & set(gs)))
    if not shared:
        out("actor census: no census tag in both logs (host tags %s, guest tags %s)" % (sorted(set(hi) | set(hs)), sorted(set(gi) | set(gs))))
        return False
    for tag in shared:
        for kind in KINDS:
            a = hi.get(tag, {}).get(kind, [])
            b = gi.get(tag, {}).get(kind, [])
            sa = hs.get(tag, {}).get(kind)
            sb = gs.get(tag, {}).get(kind)
            if not a and not b and sa is None and sb is None:
                continue
            exact, near, ra, rb, gd = match(a, b, tol)
            n = max(len(a), len(b))
            rate = 100.0 * (exact + near) / n if n else 100.0
            crc = "crc same" if sa and sb and sa[1] == sb[1] else "crc differs (host %s, guest %s)" % (sa[1] if sa else "-", sb[1] if sb else "-")
            lines = "" if (sa is None or sa[0] == len(a)) and (sb is None or sb[0] == len(b)) else " (item lines cut by a radius: summary %s / %s)" % (
                sa[0] if sa else "-", sb[0] if sb else "-")
            g = "; by GUID %d, place difference p50 %.2f max %.2f m" % (len(gd), pct(gd, 0.5), max(gd)) if gd else ""
            out("actor census tag=%d %s: host %d, guest %d; matched %d (exact %d, within %.1f m %d) = %.1f%%; only host %d, only guest %d; %s%s%s"
                % (tag, kind, len(a), len(b), exact + near, exact, tol, near, rate, len(ra), len(rb), crc, g, lines))
            if kind == "cargo" and (ra or rb):
                # the unmatched pieces by +0x80 (the holder's kind byte: 0 none, 1 Sam, the world's own holders above)
                def by_holder(rest):
                    c = {}
                    for x in rest:
                        h = x[2] if len(x) > 2 else None
                        c[h] = c.get(h, 0) + 1
                    return " ".join("%s:%d" % ("?" if h is None else h, n) for h, n in sorted(c.items(), key=lambda kv: (kv[0] is None, kv[0] or 0)))
                out("  unmatched cargo by holder kind (+0x80): host %s; guest %s" % (by_holder(ra) or "-", by_holder(rb) or "-"))
            for who, rest in (("host", ra), ("guest", rb)):
                for k, p, *_ in rest[:list_n]:
                    out("  only %s: %s at (%.1f, %.1f, %.1f)" % (who, k, p[0], p[1], p[2]))
    return True


def self_test():
    fails = []

    def check(c, what):
        if not c:
            fails.append(what)

    host = [
        "[census] tag=1 bot 000 id 0x0A2001 DSDeliveryBotGameActor state 2 key g:00112233445566778899AABBCCDDEEFF at (1.00, 2.00, 3.00) hdg 0, 5.0 m; locator yes guid x",
        "[census] tag=1 cart 000 id 0x0C2001 DSCartGameActor state 0 key p:DSCartGameActor@10,0,0 at (10.40, 0.00, 0.00) hdg 0, 5.0 m; locator none guid -",
        "[census] tag=1 cart 001 id 0x0C2002 DSCartGameActor state 0 key p:DSCartGameActor@50,0,0 at (50.00, 0.00, 0.00) hdg 0, 5.0 m; locator none guid -",
        "[census] tag=1 cargo 0000 idx 1 code 100 key c:100@1,1,1 at (1.00, 1.00, 1.00) 1.0 m; state 0/1 held 0 holder 0/0",
        "[census] tag=1 cargo 0001 idx 2 code 100 key c:100@1,1,1 at (1.10, 1.00, 1.00) 1.0 m; state 0/1 held 0 holder 0/0",
        "[census] tag=1 cargo 0002 idx 3 code 200 key c:200:h3 at (9.00, 9.00, 9.00) 1.0 m; state 0/1 held 1 holder 3/3",
        "[census] tag=1 bots 1 (GUID 1, no place 0), crc 0x0000AAAA, duplicate keys 0",
        "[census] tag=1 carts 2 (GUID 0, no place 0), crc 0x0000BBBB, duplicate keys 0",
        "[census] tag=1 cargo 3 (held 1, no place 0), crc 0x0000CCCC, duplicate keys 1",
    ]
    guest = [
        "[census] tag=1 bot 000 id 0x0A2005 DSDeliveryBotGameActor state 2 key g:00112233445566778899AABBCCDDEEFF at (1.00, 2.00, 4.00) hdg 0, 5.0 m; locator yes guid x",
        "[census] tag=1 cart 000 id 0x0C2009 DSCartGameActor state 0 key p:DSCartGameActor@11,0,0 at (10.60, 0.00, 0.00) hdg 0, 5.0 m; locator none guid -",
        "[census] tag=1 cargo 0000 idx 7 code 100 key c:100@1,1,1 at (1.00, 1.00, 1.00) 1.0 m; state 0/1 held 0 holder 0/0",
        "[census] tag=1 cargo 0001 idx 8 code 100 key c:100@2,1,1 at (1.50, 1.00, 1.00) 1.0 m; state 0/1 held 0 holder 0/0",
        "[census] tag=1 cargo 0002 idx 9 code 200 key c:200:h3 at (90.00, 9.00, 9.00) 1.0 m; state 0/1 held 1 holder 3/3",
        "[census] tag=1 cargo 0003 idx 10 code 300 key c:300@5,5,5 at (5.00, 5.00, 5.00) 1.0 m; state 0/1 held 0 holder 0/0",
        "[census] tag=1 bots 1 (GUID 1, no place 0), crc 0x0000AAAA, duplicate keys 0",
        "[census] tag=1 carts 1 (GUID 0, no place 0), crc 0x0000BBBC, duplicate keys 0",
        "[census] tag=1 cargo 4 (held 1, no place 0), crc 0x0000CCCD, duplicate keys 0",
    ]
    out = []
    ok = report(read_lines(host), read_lines(guest), 2.0, 5, out.append)
    check(ok, "a shared tag")
    text = "\n".join(out)
    check("tag=1 bot: host 1, guest 1; matched 1 (exact 1, within 2.0 m 0) = 100.0%; only host 0, only guest 0; crc same; by GUID 1, place "
          "difference p50 1.00 max 1.00 m" in text, "bots")
    check("tag=1 cart: host 2, guest 1; matched 1 (exact 0, within 2.0 m 1) = 50.0%; only host 1, only guest 0; crc differs (host 0000BBBB, guest 0000BBBC)"
          in text, "carts")
    check("tag=1 cargo: host 3, guest 4; matched 3 (exact 2, within 2.0 m 1) = 75.0%; only host 0, only guest 1;" in text, "cargo")
    check("only guest: c:300@5,5,5" in text, "the list")
    # a held key never matches by place; a GUID key never matches by place
    check("unmatched cargo by holder kind (+0x80): host -; guest 0:1" in text, "the holder breakdown")
    e, n, ra, rb, _ = match([("c:1:h3", (0, 0, 0))], [("c:1:h4", (0, 0, 0))], 5.0)
    check((e, n, len(ra), len(rb)) == (0, 0, 1, 1), "held keys exact only")
    e, n, ra, rb, _ = match([("g:AA", (0, 0, 0))], [("g:BB", (0, 0, 0))], 5.0)
    check((e, n) == (0, 0), "GUID keys exact only")
    # another class or code never matches by place; nearest pairs first
    e, n, ra, rb, _ = match([("p:A@0,0,0", (0, 0, 0))], [("p:B@0,0,0", (0.1, 0, 0))], 5.0)
    check((e, n) == (0, 0), "classes")
    e, n, ra, rb, _ = match([("c:1@0,0,0", (0.4, 0, 0)), ("c:1@3,0,0", (2.6, 0, 0))], [("c:1@1,0,0", (1.0, 0, 0)), ("c:1@2,0,0", (2.4, 0, 0))], 2.0)
    check((e, n, ra, rb) == (0, 2, [], []), "nearest first")
    check(not report(read_lines(host), read_lines([]), out=out.append), "no shared tag")
    for f in fails:
        print("FAIL:", f)
    print("actor-census-compare self-test: %d failed" % len(fails))
    return not fails


def main():
    args = sys.argv[1:]
    if "--self-test" in args:
        return 0 if self_test() else 1
    tol, list_n = 2.0, 0
    if "--tol" in args:
        tol = float(args[args.index("--tol") + 1])
    if "--list" in args:
        list_n = int(args[args.index("--list") + 1])
    if "--logs" in args:
        i = args.index("--logs")
        host_log, guest_log = args[i + 1], args[i + 2]
    elif args and not args[0].startswith("--"):
        run = args[0].rstrip("\\/")
        host_log, guest_log = run + "/game/stranded_together.log", run + "/guest/game/stranded_together.log"
    else:
        print(__doc__)
        return 2
    return 0 if report(read(host_log), read(guest_log), tol, list_n) else 1


if __name__ == "__main__":
    sys.exit(main())
