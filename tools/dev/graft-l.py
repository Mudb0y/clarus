#!/usr/bin/env python3
"""graft-l.py -- graft the British English syllabic lateral L into the US English models.

usage: tools/dev/graft-l.py [ROOT]

Rewrites ROOT's (default .) lang/enus/data/{realise,timing,targets}.clm, which must be as fitted
(without L), from them and lang/engb/data's models. Run it again whenever the US models are refitted.

US English has no L of its own. This gives it one:

  * the L segment itself is timed and shaped by the engb models' measured trees for L: each engb
    tree is pruned to the case "this segment is L" (sound L, class syllabic, from phoneme L), its
    remaining tests are translated to the US numbering (sounds and phonemes by symbol, with US a
    taken as the British @ of LOT, and the US flap and glottal stop as the d and t they come
    from; codes by name), and it is put under a new root test that sends every other sound on to
    the US tree;

  * the US trees of the segments around an L read it as the x l it replaces: a segment after it
    sees l (snd_prev, snd_prev2, prev_snd, ph_prev), a segment before it sees x (snd_next,
    snd_next2, snd_next3, next_snd, ph_next), the contexts the US models were fitted on for
    "-Cxl"; where a test on the neighbour's class tells the class of x (vowel) or l (liquid) from
    L's (syllabic), an L-only branch takes x's or l's way, and tests below it on that neighbour
    are decided as for x or l.

Nothing else changes: speech without an L is the same, sample for sample. The model's check lines
are renumbered for the leaves the graft moves, and its output lines count the new entries.
"""
import os
import re
import sys


class Node:
    __slots__ = ("feat", "op", "arg", "yes", "no", "leaf")

    def __init__(self, feat=None, op=None, arg=None, yes=None, no=None, leaf=None):
        self.feat, self.op, self.arg, self.yes, self.no, self.leaf = feat, op, arg, yes, no, leaf

    @property
    def is_leaf(self):
        return self.leaf is not None


class Tree:
    def __init__(self, header, root, style):
        self.header = header          # tokens after 'tree'
        self.root = root
        self.style = style            # 'none' or 'bar'

    @property
    def name(self):
        return self.header[0]

    @property
    def fset(self):
        return self.header[1]


class Model:
    """Keeps the file as a list of items; trees, sets, pools and uses are parsed in place."""

    def __init__(self, path):
        self.path = path
        self.header = []      # '#:' lines
        self.items = []       # ('raw', line) | ('set', name) | ('tree', name) | ('pool', name) | ('uses', idx)
        self.sets = {}        # name -> [vocab, [tokens]]
        self.trees = {}
        self.pools = {}       # name -> [kind_tokens, [(recname, tokens)]]
        self.shapes = {}      # name -> [tokens]
        self.vocab = {}       # vocab name -> (domain, {sym: num})
        self.special = {}     # vocab name -> {sym: num}
        self.uses = []        # (set, feature, kind, vocab)
        self._read()

    # ---- reading ------------------------------------------------------------------------------
    def _read(self):
        lines = open(self.path, encoding="latin-1").read().split("\n")
        if lines and lines[-1] == "":
            lines.pop()
        i = 0
        while i < len(lines) and lines[i].startswith("#:"):
            self.header.append(lines[i])
            i += 1
        while i < len(lines):
            line = lines[i]
            w = line.split()
            if not w or w[0].startswith("#"):
                self.items.append(("raw", line))
                i += 1
                continue
            if w[0] == "vocab":
                syms = {}
                for t in w[3:]:
                    s, n = t.rsplit("=", 1)
                    syms[s] = int(n)
                self.vocab[w[1]] = (w[2], syms)
                self.items.append(("raw", line))
            elif w[0] == "special":
                self.special.setdefault(w[1], {})
                for t in w[2:]:
                    s, n = t.rsplit("=", 1)
                    self.special[w[1]][s] = int(n)
                self.items.append(("raw", line))
            elif w[0] == "uses":
                self.uses.append((w[1], w[2], w[3], w[4] if len(w) > 4 else None))
                self.items.append(("uses", len(self.uses) - 1))
            elif w[0] == "set":
                self.sets[w[1]] = [w[2], w[3:]]
                self.items.append(("set", w[1]))
            elif w[0] == "shape":
                self.shapes[w[1]] = w[2:]
                self.items.append(("raw", line))
            elif w[0] == "pool":
                name = w[1]
                recs = []
                i += 1
                while lines[i].split()[0] != "end":
                    t = lines[i].split()
                    assert t[0] == "rec", lines[i]
                    recs.append((t[1], t[2:]))
                    i += 1
                self.pools[name] = [w[2:], recs]
                self.items.append(("pool", name))
            elif w[0] == "tree":
                body = []
                i += 1
                while lines[i].strip() != "end":
                    body.append(lines[i])
                    i += 1
                style = "bar" if any(l.startswith("    ") for l in body) else "none"
                toks = [self._node_tokens(l) for l in body]
                pos = [0]

                def build():
                    t = toks[pos[0]]
                    pos[0] += 1
                    if t[0] == "=":
                        return Node(leaf=t[1])
                    assert t[0] == "?", t
                    n = Node(t[1], t[2], t[3])
                    n.yes = build()
                    n.no = build()
                    return n
                root = build()
                assert pos[0] == len(toks), (w, pos[0], len(toks))
                self.trees[w[1]] = Tree(w[1:], root, style)
                self.items.append(("tree", w[1]))
            elif w[0] in ("table", "form"):
                self.items.append(("raw", line))
                i += 1
                while lines[i].strip() != "end":
                    self.items.append(("raw", lines[i]))
                    i += 1
                self.items.append(("raw", lines[i]))
            else:
                self.items.append(("raw", line))
            i += 1

    @staticmethod
    def _node_tokens(line):
        t = line.split()
        while t and (t[0] == "|" or re.fullmatch(r"\|\d+", t[0])):
            t = t[1:]
        return t

    # ---- lookups ------------------------------------------------------------------------------
    def feat_vocab(self, fset, feat):
        for s, f, k, v in self.uses:
            if s == fset and f == feat:
                return k, v
        return None

    def num(self, vocab, tok):
        """Token of a vocabulary -> number."""
        if vocab in self.vocab and tok in self.vocab[vocab][1]:
            return self.vocab[vocab][1][tok]
        if vocab in self.special and tok in self.special[vocab]:
            return self.special[vocab][tok]
        return int(tok)

    def sym(self, vocab, num):
        for s, n in self.vocab.get(vocab, ("", {}))[1].items():
            if n == num:
                return s
        return None

    # ---- writing ------------------------------------------------------------------------------
    def write(self, path):
        out = list(self.header)
        for kind, v in self.items:
            if kind == "raw":
                out.append(v)
            elif kind == "uses":
                s, f, k, voc = self.uses[v]
                out.append(" ".join(x for x in ("uses", s, f, k, voc) if x))
            elif kind == "set":
                voc, toks = self.sets[v]
                out.append(" ".join(["set", v, voc] + toks))
            elif kind == "pool":
                hdr, recs = self.pools[v]
                out.append(" ".join(["pool", v] + hdr))
                for rn, t in recs:
                    out.append("    " + " ".join(["rec", rn] + t))
                out.append("end")
            elif kind == "tree":
                tr = self.trees[v]
                out.append(" ".join(["tree"] + tr.header))
                stack = [(tr.root, 0)]
                while stack:
                    n, d = stack.pop()
                    pre = ("    " + "| " * d) if tr.style == "bar" else ""
                    if n.is_leaf:
                        out.append(f"{pre}= {n.leaf}")
                    else:
                        out.append(f"{pre}? {n.feat} {n.op} {n.arg}")
                        stack.append((n.no, d + 1))
                        stack.append((n.yes, d + 1))
                out.append("end")
        open(path, "w", encoding="latin-1").write("\n".join(out) + "\n")


def leaves(n):
    out, st = [], [n]
    while st:
        x = st.pop()
        if x.is_leaf:
            out.append(x)
        else:
            st.append(x.no)
            st.append(x.yes)
    return out


def size(n):
    c, st = 0, [n]
    while st:
        x = st.pop()
        c += 1
        if not x.is_leaf:
            st.append(x.yes)
            st.append(x.no)
    return c


VOWEL, LIQUID, SYLLABIC = 1, 4, 11
NEXT = {"snd_next": "cls_next", "snd_next2": None, "snd_next3": None, "next_snd": None, "ph_next": "cls_next"}
PREV = {"snd_prev": "cls_prev", "snd_prev2": None, "prev_snd": None, "ph_prev": None}
CLASS_OF = {"cls_next": (VOWEL, ("snd_next", "ph_next")), "cls_prev": (LIQUID, ("snd_prev",))}
SOUND_TO_GB = {"a": "@"}                       # US sound -> the engb sound its contexts are read as
PHONEME_TO_GB = {"a": "@", "F": "d", "?": "t"}


def read_codes(root, tag):
    codes = {}
    for name in ("codes.tsv", "codes-core.tsv"):
        p = os.path.join(root, "lang", tag, "data", name)
        if not os.path.exists(p):
            continue
        for line in open(p, encoding="utf-8"):
            if line.startswith("#") or not line.strip():
                continue
            col, nm, num = line.rstrip("\n").split("\t")[:3]
            codes.setdefault(col, {})[nm] = int(num)
    return codes


class Grafter:
    def __init__(self, root, kind):
        self.kind = kind
        self.U = Model(os.path.join(root, "lang/enus/data", kind + ".clm"))
        self.G = Model(os.path.join(root, "lang/engb/data", kind + ".clm"))
        self.ucodes = read_codes(root, "enus")
        self.gcodes = read_codes(root, "engb")
        self.newsets = {}
        self.setcontent = {}
        for name, (voc, toks) in self.U.sets.items():
            self.setcontent[(voc, frozenset(self.U.num(voc, t) for t in toks))] = name
        self.nset = 0
        self.Lsound = self.Lphon = None
        self.add_L_to_vocab()

    # ---- the vocabularies ---------------------------------------------------------------------
    def add_L_to_vocab(self):
        for voc in ("sound", "phoneme"):
            if voc not in self.U.vocab:
                continue
            dom, syms = self.U.vocab[voc]
            assert "L" not in syms, "already grafted"
            n = max(syms.values()) + 1
            syms["L"] = n
            if voc == "sound":
                self.Lsound = n
            else:
                self.Lphon = n
            for k, (kind, v) in enumerate(self.U.items):
                if kind == "raw" and v.split()[:3] == ["vocab", voc, dom]:
                    self.U.items[k] = ("raw", v + f" L={n}")
                    break
        if self.kind == "realise":          # the realise model names no sounds: inventory order
            self.Lsound = 38

    def domain(self, M, voc):
        """'sound' | 'phoneme' | ('code', column) | None for a vocabulary of model M."""
        if voc in ("sound", "phoneme"):
            return voc
        dom = M.vocab.get(voc, (None,))[0]
        if dom is None:
            return None
        if dom.startswith("code"):
            return ("code", dom.split(":", 1)[1] if ":" in dom else None)
        return None

    def numeric_style(self, M, voc):
        for v, toks in M.sets.values():
            if v == voc and toks:
                return all(re.fullmatch(r"-?\d+", t) for t in toks)
        return True

    def tok(self, voc, num):
        if not self.numeric_style(self.U, voc):
            s = self.U.sym(voc, num)
            if s is not None:
                return s
            for s2, n2 in self.U.special.get(voc, {}).items():
                if n2 == num:
                    return s2
        return str(num)

    def set_name(self, voc, nums):
        key = (voc, frozenset(nums))
        if key in self.setcontent:
            return self.setcontent[key]
        name = f"sL{self.nset}"
        self.nset += 1
        toks = [self.tok(voc, n) for n in sorted(nums)]
        self.U.sets[name] = [voc, toks]
        self.newsets[name] = True
        self.setcontent[key] = name
        return name

    # ---- US numbers -> engb numbers ---------------------------------------------------------------
    def code_column(self, feat, dom):
        col = dom[1] or feat
        return "w_accent" if col == "w_accent_prev" else col

    def universe(self, feat, voc):
        dom = self.domain(self.U, voc)
        specials = set(self.U.special.get(voc, {}).values())
        if dom in ("sound", "phoneme"):
            return set(self.U.vocab[voc][1].values()) | specials
        col = self.code_column(feat, dom)
        return set(self.ucodes.get(col, {}).values()) | specials

    def to_gb(self, feat, uvoc, gvoc, u):
        """The engb number a US value is read as, or None."""
        dom = self.domain(self.U, uvoc)
        for s, n in self.U.special.get(uvoc, {}).items():
            if n == u:
                return self.G.special.get(gvoc, {}).get(s, u)
        if dom in ("sound", "phoneme"):
            sym = self.U.sym(uvoc, u)
            sym = (SOUND_TO_GB if dom == "sound" else PHONEME_TO_GB).get(sym, sym)
            return self.G.vocab[gvoc][1].get(sym)
        col = self.code_column(feat, dom)
        name = next((nm for nm, v in self.ucodes.get(col, {}).items() if v == u), None)
        return self.gcodes.get(col, {}).get(name)

    # ---- the engb tree for L, in US numbers -----------------------------------------------------
    def spec_gb(self, n, gset, uset, known, pool_map):
        if n.is_leaf:
            return Node(leaf=pool_map(n.leaf) if pool_map else n.leaf)
        f = n.feat
        if f in known:
            kind, voc = self.G.feat_vocab(gset, f)
            v = known[f]
            if n.op == "is":
                yes = self.G.num(voc, n.arg) == v
            elif n.op == "in":
                yes = v in {self.G.num(voc, t) for t in self.G.sets[n.arg][1]}
            else:
                yes = v < int(n.arg)
            return self.spec_gb(n.yes if yes else n.no, gset, uset, known, pool_map)
        gk, gvoc = self.G.feat_vocab(gset, f)
        if self.U.feat_vocab(uset, f) is None:
            if gvoc and gvoc not in self.U.vocab:
                self.copy_vocab(gvoc)
            self.U.uses.append((uset, f, gk, gvoc))
            self.U.items.insert(self.last_uses_index(uset) + 1, ("uses", len(self.U.uses) - 1))
            print(f"  {self.kind}: declared {f} ({gk} {gvoc}) for set {uset}", file=sys.stderr)
        uk, uvoc = self.U.feat_vocab(uset, f)
        yes = lambda: self.spec_gb(n.yes, gset, uset, known, pool_map)
        no = lambda: self.spec_gb(n.no, gset, uset, known, pool_map)
        if n.op == "<":
            return Node(f, "<", n.arg, yes(), no())
        gmem = ({self.G.num(gvoc, n.arg)} if n.op == "is"
                else {self.G.num(gvoc, t) for t in self.G.sets[n.arg][1]})
        dom = self.domain(self.U, uvoc)
        if dom is None:                                  # same numbers in both
            umem = gmem
        else:
            umem = {u for u in self.universe(f, uvoc) if self.to_gb(f, uvoc, gvoc, u) in gmem}
        if not umem:
            return no()
        if len(umem) == 1 and n.op == "is":
            return Node(f, "is", self.tok(uvoc, next(iter(umem))), yes(), no())
        return Node(f, "in", self.set_name(uvoc, umem), yes(), no())

    def copy_vocab(self, voc):
        """Declare an engb vocabulary the US model lacks (one of the schema's, the same in both)."""
        dom, syms = self.G.vocab[voc]
        lines = [" ".join(["vocab", voc, dom] + [f"{k}={v}" for k, v in syms.items()])]
        self.U.vocab[voc] = (dom, dict(syms))
        if voc in self.G.special:
            self.U.special[voc] = dict(self.G.special[voc])
            lines.append(" ".join(["special", voc] + [f"{k}={v}" for k, v in self.G.special[voc].items()]))
        last = max(k for k, (kind, v) in enumerate(self.U.items)
                   if kind == "raw" and (v.startswith("vocab ") or v.startswith("special ")))
        self.U.items[last + 1:last + 1] = [("raw", l) for l in lines]
        print(f"  {self.kind}: declared vocabulary {voc}", file=sys.stderr)

    def last_uses_index(self, uset):
        last = None
        for k, (kind, v) in enumerate(self.U.items):
            if kind == "uses" and self.U.uses[v][0] == uset:
                last = k
        return last

    # ---- the US tree, with L read as x after a segment and l before it ---------------------------
    def proxy_of(self, f):
        return "x" if f in NEXT else "l"

    def us(self, n, uset, facts):
        if n.is_leaf:
            return Node(leaf=n.leaf)
        f = n.feat
        rec = lambda m, fa=facts: self.us(m, uset, fa)
        if f in NEXT or f in PREV:
            kind, voc = self.U.feat_vocab(uset, f)
            p = self.U.num(voc, self.proxy_of(f))
            L = self.U.vocab[voc][1]["L"]
            mem = ({self.U.num(voc, n.arg)} if n.op == "is"
                   else {self.U.num(voc, t) for t in self.U.sets[n.arg][1]})
            if facts.get(f) == "L":
                return rec(n.yes if p in mem else n.no)
            if p in mem and facts.get(f) != "notL":
                return Node(f, "in", self.set_name(voc, mem | {L}), rec(n.yes), rec(n.no))
            return Node(f, n.op, n.arg, rec(n.yes), rec(n.no))
        if f in CLASS_OF and n.op in ("is", "in"):
            pc, sfs = CLASS_OF[f]
            sf = next((s for s in sfs if self.U.feat_vocab(uset, s)), None)
            kind, voc = self.U.feat_vocab(uset, f)
            mem = ({self.U.num(voc, n.arg)} if n.op == "is"
                   else {self.U.num(voc, t) for t in self.U.sets[n.arg][1]})
            if sf is not None and facts.get(sf) == "L":
                return rec(n.yes if pc in mem else n.no)
            if sf is not None and facts.get(sf) != "notL" and (pc in mem) != (SYLLABIC in mem):
                svoc = self.U.feat_vocab(uset, sf)[1]
                Lnum = self.U.vocab[svoc][1]["L"]
                yesL = rec(n.yes if pc in mem else n.no, {**facts, sf: "L"})
                notL = {**facts, sf: "notL"}
                return Node(sf, "is", self.tok(svoc, Lnum), yesL,
                            Node(f, n.op, n.arg, rec(n.yes, notL), rec(n.no, notL)))
        return Node(f, n.op, n.arg, rec(n.yes), rec(n.no))

    # ---- pools ------------------------------------------------------------------------------------
    def pool_mapper(self, gtree):
        if len(gtree.header) < 4 or gtree.header[2] != "record":
            return None
        pname = gtree.header[3]
        gpool = dict(self.G.pools[pname][1])
        upool = self.U.pools[pname]
        content = {tuple(t): rn for rn, t in upool[1]}
        names = {rn for rn, _ in upool[1]}
        shaped = upool[0][:1] == ["shaped"]

        def shape_of(gname):
            forms = self.G.shapes[gname]
            for un, uf in self.U.shapes.items():
                if uf == forms:
                    return un
            un = "gL" + gname
            self.U.shapes[un] = forms
            last = max(k for k, (kind, v) in enumerate(self.U.items)
                       if kind == "raw" and v.startswith("shape "))
            self.U.items.insert(last + 1, ("raw", " ".join(["shape", un] + forms)))
            return un

        def mapper(gname):
            toks = list(gpool[gname])
            if shaped:
                toks[0] = shape_of(toks[0])
            elif self.kind == "realise":                 # count, then (sound, of, onset) triples
                for k in range(int(toks[0])):
                    gs = self.G.sym("sound", int(toks[1 + 3 * k])) if "sound" in self.G.vocab else None
                    gs = gs or GB_SOUNDS[int(toks[1 + 3 * k])]
                    toks[1 + 3 * k] = str(US_SOUNDS.index(gs))
            key = tuple(toks)
            if key in content:
                return content[key]
            un = "gL" + gname
            while un in names:
                un += "x"
            names.add(un)
            upool[1].append((un, toks))
            content[key] = un
            return un
        return mapper

    # ---- the graft --------------------------------------------------------------------------------
    def run(self):
        cur = "ph" if self.kind == "realise" else "snd"
        allnot = None
        changed = []
        for name, ut in self.U.trees.items():
            uset = ut.fset
            root = self.us(ut.root, uset, {})
            gt = self.G.trees.get(name)
            # the nucleus trees are asked at a vowel head, which an L syllable has none of, and a
            # constant is the same for every segment
            if (gt is not None and self.U.feat_vocab(uset, cur) is not None and
                    not name.startswith("nucleus") and not ut.root.is_leaf):
                gset = gt.fset
                known = {}
                for f, val in (("snd", "L"), ("ph", "L"), ("of", "L")):
                    fv = self.G.feat_vocab(gset, f)
                    if fv:
                        known[f] = self.G.num(fv[1], val)
                if self.G.feat_vocab(gset, "cls"):
                    known["cls"] = SYLLABIC
                gl = self.spec_gb(gt.root, gset, uset, known, self.pool_mapper(gt))
                voc = self.U.feat_vocab(uset, cur)[1]
                if allnot is None or allnot[0] != voc:
                    allnot = (voc, self.set_name(voc, set(self.U.vocab[voc][1].values()) - {self.U.vocab[voc][1]["L"]}))
                root = Node(cur, "in", allnot[1], root, gl)
                changed.append(name)
            ut.root = root
        return changed

    def fix_header(self):
        for k, h in enumerate(self.U.header):
            m = re.match(r"#: output (\S+) class=tree (.*)entries=(\d+)(.*)", h)
            if not m or m.group(1) not in self.U.trees:
                continue
            t = self.U.trees[m.group(1)]
            lv = leaves(t.root)
            n = len(lv)
            if len(t.header) >= 4 and t.header[2] == "record":
                n += len({x.leaf for x in lv})
            self.U.header[k] = f"#: output {m.group(1)} class=tree {m.group(2)}entries={n}{m.group(4)}"


def renumber_checks(M):
    """Check lines name the entry their answer comes from, the pre-order rank of its leaf (features a
    check leaves out read as 0); the graft moves leaves, so each entry is worked out again."""
    def count(n):
        c, st = 0, [n]
        while st:
            x = st.pop()
            if x.is_leaf:
                c += 1
            else:
                st += [x.yes, x.no]
        return c
    for k, (kind, line) in enumerate(M.items):
        if kind != "raw" or not line.startswith("check "):
            continue
        w = line.split()
        if w[1] not in M.trees or not w[-1].startswith("@"):
            continue
        t = M.trees[w[1]]
        arrow = w.index("->")
        feats = {}
        for tok in w[2:arrow]:
            f, v = tok.split("=", 1)
            kv = M.feat_vocab(t.fset, f)
            feats[f] = M.num(kv[1], v) if kv and kv[1] else int(v)
        n, r = t.root, 0
        while not n.is_leaf:
            voc = M.feat_vocab(t.fset, n.feat)[1]
            v = feats.get(n.feat, 0)
            if n.op == "in":
                yes = v in {M.num(voc, x) for x in M.sets[n.arg][1]}
            elif n.op == "is":
                yes = v == M.num(voc, n.arg)
            else:
                yes = v < int(n.arg)
            if yes:
                n = n.yes
            else:
                r += count(n.yes)
                n = n.no
        assert n.leaf == w[arrow + 1], line
        M.items[k] = ("raw", " ".join(w[:-1] + [f"@{r}"]))


US_SOUNDS = ["\\xA4", "A", "D", "E", "F", "G", "H", "I", "R", "S", "T", "U", "X", "Z", "a", "b", "c", "d", "e", "f",
             "g", "i", "k", "l", "m", "n", "o", "p", "r", "s", "t", "u", "v", "w", "x", "y", "z", "?", "L"]
GB_SOUNDS = ["\\xA4", "@", "A", "D", "E", "F", "G", "H", "I", "L", "R", "S", "T", "U", "X", "Z", "a", "b", "c", "d",
             "e", "f", "g", "i", "k", "l", "m", "n", "o", "p", "r", "s", "t", "u", "v", "w", "x", "y", "z", "?"]

NOTE = ("#: note the syllabic lateral L, which US English lacks, is grafted from the engb model's measured "
        "trees for L by tools/dev/graft-l.py: under a root test that sends every other sound on to the US "
        "tree unchanged, and with the US trees reading an L beside a segment as the x l it replaces")


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "."
    for kind in ("realise", "timing", "targets"):
        g = Grafter(root, kind)
        changed = g.run()
        g.fix_header()
        if not any(h.startswith("#: note the syllabic lateral L") for h in g.U.header):
            g.U.header.append(NOTE)
        last = max(k for k, (kd, v) in enumerate(g.U.items) if kd == "set")
        g.U.items[last + 1:last + 1] = [("set", nm) for nm in g.newsets]
        used = set()
        for t in g.U.trees.values():
            st = [t.root]
            while st:
                x = st.pop()
                if not x.is_leaf:
                    if x.op == "in":
                        used.add(x.arg)
                    st += [x.yes, x.no]
        dropped = [nm for kd, nm in g.U.items if kd == "set" and nm not in used]
        g.U.items = [(kd, v) for kd, v in g.U.items if not (kd == "set" and v not in used)]
        print(f"{kind}: dropped {len(dropped)} sets no tree reads any more", file=sys.stderr)
        renumber_checks(g.U)
        g.U.write(os.path.join(root, "lang/enus/data", kind + ".clm"))
        print(f"{kind}: grafted L into {len(changed)} trees, {len(g.newsets)} new sets", file=sys.stderr)


if __name__ == "__main__":
    main()
