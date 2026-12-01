#!/usr/bin/env python3
"""Prototype: VHDL entities that Verilog instantiates, for a simulator that reads Verilog only.

    bridge.py config.json out.v

GHDL turns an entity into Verilog (`ghdl --synth --out=verilog`), but only for one set of
generics at a time, with the case of the names as declared, and Verilog cannot hand it
parameters. The bridge writes, for every entity, a Verilog module of the same name with
parameters and ports as the Verilog code uses them. It finds out which parameters are used by
letting Verilator elaborate the design with empty stand-ins for the entities (--json-only),
then synthesizes the entity once for every distinct set, and the module chooses among those
with `generate if`. The Verilog sources are not changed.

The config:
  ghdl:    {"std": "93", "flags": [...], "files": [VHDL in analysis order]}
  verilog: [Verilog sources; the whole design except the VHDL]
  verilator: [options for the elaboration, e.g. --top-module, -Wno-...]
  entities: {"name": {"generics": [["Adr", "int"], ["def", "vec64"]]}}   (kinds: int, vecN, bool)
"""
import collections, json, os, re, subprocess, sys, tempfile

GHDL = os.path.expanduser('~/tools/oss-cad-suite/bin/ghdl')
VERILATOR = os.path.expanduser('~/tools/oss-cad-suite/bin/verilator')
KEYWORDS = {'break', 'continue', 'return', 'do', 'const', 'var', 'type', 'class', 'new', 'null',
            'this', 'super', 'local', 'static', 'package', 'program', 'interface', 'logic', 'bit',
            'byte', 'int', 'string', 'event', 'final', 'with', 'wait', 'unique', 'priority',
            'ref', 'union', 'struct', 'enum', 'virtual', 'void', 'task', 'function', 'cover',
            'property', 'sequence', 'randomize', 'solve', 'let', 'alias', 'bind', 'checker'}


def run(cmd, check=True):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if check and r.returncode != 0:
        sys.exit('failed: %s\n%s' % (' '.join(cmd), r.stderr[-1500:]))
    return r


def synth(cfg, entity, generics):
    g = cfg['ghdl']
    cmd = [GHDL, '--synth', '--std=' + g['std']] + g['flags'] + ['--out=verilog']
    cmd += ['-g%s=%s' % kv for kv in generics] + g['files'] + ['-e', entity]
    return run(cmd).stdout


def ghdl_value(kind, value):
    if kind == 'int':
        return str(value)
    if kind == 'bool':
        return 'true' if value else 'false'
    return format(value, '0%db' % int(kind[3:]))          # vecN


def zero_generics(entity_cfg):
    return [(n, ghdl_value(k, 0)) for n, k in entity_cfg.get('generics', [])]


def strip_comments(t):
    return re.sub(r'//[^\n]*|/\*.*?\*/', ' ', t, flags=re.S)


def spellings(verilog_texts, entity):
    """The names Verilog uses for the ports and parameters of `entity`, by lower case."""
    ports, params = {}, {}
    pat = re.compile(r'(?<![\w.])%s\b\s*(#\s*\()?' % re.escape(entity), re.I)

    def group(text, i):             # text[i] == '(': returns the index after the matching ')'
        depth = 0
        for k in range(i, len(text)):
            depth += text[k] == '('
            depth -= text[k] == ')'
            if depth == 0:
                return k + 1
        return len(text)
    for raw in verilog_texts:
        t = strip_comments(raw)
        for m in pat.finditer(t):
            i = m.end()
            if m.group(1):
                j = group(t, i - 1)
                for n in re.findall(r'\.\s*(\w+)\s*\(', t[i - 1:j]):
                    params.setdefault(n.lower(), n)
                i = j
            m2 = re.match(r'\s*(\w+)\s*(\[[^\]]*\])?\s*\(', t[i:])
            if not m2 or m2.group(1) in ('module', 'begin', 'end'):
                continue
            i += m2.end() - 1
            j = group(t, i)
            for n in re.findall(r'\.\s*(\w+)\s*\(', t[i:j]):
                ports.setdefault(n.lower(), n)
    return ports, params


PORT = re.compile(r'(input|output|inout)\s*(\[[^\]]*\])?\s*(\\\S+\s|\w+)')


def header(text, top):
    """(name, direction, range) of the ports of the module `top` in synthesized Verilog."""
    m = re.search(r'^module\s+(\\\S+\s|%s)\s*\((.*?)\);' % re.escape(top), text, re.S | re.M | re.I)
    if not m:
        sys.exit('no module %s in the synthesized text' % top)
    return m.group(1).strip(), [(p[2], p[0], p[1]) for p in PORT.findall(m.group(2))]


def sanitize(text):
    """Words that are keywords in SystemVerilog, used as names by GHDL."""
    for k in KEYWORDS:
        text = re.sub(r'(?<![\w$\\])%s(?![\w$])' % k, k + '_v', text)
    return text


def decl(direction, rng, name):
    return '%s %s%s' % (direction, rng + ' ' if rng else '', name if name.startswith('\\') else name)


def main():
    cfg = json.load(open(sys.argv[1]))
    out_path = sys.argv[2]
    entities = cfg['entities']
    verilog_texts = [open(f).read() for f in cfg['verilog']]

    # --- what the Verilog calls the names, and the interface of every entity ---
    interfaces, stubs = {}, []
    for e, ec in entities.items():
        text = synth(cfg, e, zero_generics(ec))
        top, ports = header(text, e)
        ports_sp, params_sp = spellings(verilog_texts, e)
        named = []
        for n, d, r in ports:
            spell = ports_sp.get(n.lower(), n)
            named.append((n, spell, d, r))
        gens = [(params_sp.get(n.lower(), n), n, k) for n, k in ec.get('generics', [])]
        interfaces[e] = (named, gens)
        ptype = lambda k: 'integer' if k == 'int' else ('bit' if k == 'bool' else '[%d:0]' % (int(k[3:]) - 1))
        pdecl = ''
        if gens:
            pdecl = ' #(%s)' % ', '.join('parameter %s %s = 0' % (ptype(k), sp) for sp, n, k in gens)
        stubs.append('module %s%s (%s);\nendmodule\n' % (
            e, pdecl, ', '.join(decl(d, r, sp) for n, sp, d, r in named)))

    # --- pass 1: Verilator elaborates the design with the stubs ---
    with tempfile.TemporaryDirectory() as d:
        stub_file = os.path.join(d, 'stubs.v')
        open(stub_file, 'w').write('\n'.join(stubs))
        run([VERILATOR, '--json-only', '--Mdir', d, '-Wno-fatal', '-Wno-lint', '-Wno-style'] +
            cfg['verilator'] + cfg['verilog'] + [stub_file], check=True)
        tree = json.load(open([os.path.join(d, f) for f in os.listdir(d) if f.endswith('.tree.json')][0]))

    def collect(n, pred, acc):
        if isinstance(n, dict):
            if pred(n):
                acc.append(n)
            for v in n.values():
                collect(v, pred, acc)
        elif isinstance(n, list):
            for v in n:
                collect(v, pred, acc)
        return acc
    specs = collections.defaultdict(dict)       # entity -> {values tuple: None}
    for m in collect(tree, lambda n: n.get('type') == 'MODULE', []):
        e = m.get('origName')
        if e not in entities:
            continue
        values = {}
        for p in collect(m, lambda n: n.get('type') == 'VAR' and n.get('isParam'), []):
            c = collect(p, lambda n: n.get('type') == 'CONST', [])
            if c:
                mm = re.match(r"(\d+)'s?h([0-9a-fA-F_]+)", c[0]['name'])
                values[p['name'].lower()] = int(mm.group(2).replace('_', ''), 16) if mm else c[0]['name']
        specs[e][tuple(values.get(sp.lower(), 0) for sp, n, k in interfaces[e][1])] = None

    # --- pass 2: one synthesis for every set; a module that chooses among them ---
    result = ['// Generated by experiments/vhdl_bridge/bridge.py. VHDL entities as Verilog.\n']
    seen_modules = set()
    for e, ec in entities.items():
        named, gens = interfaces[e]
        sets = list(specs[e]) or [tuple(0 for _ in gens)]
        branches = []
        for idx, values in enumerate(sets):
            generics = [(n, ghdl_value(k, v)) for (sp, n, k), v in zip(gens, values)]
            text = synth(cfg, e, generics)
            top, _ = header(text, e)
            unit = '%s__s%d' % (e, idx)
            # rename the top module; helper modules keep their names (equal in equal runs)
            text = re.sub(r'^module\s+%s\b' % re.escape(top), 'module ' + unit, text, count=1, flags=re.M)
            for m in re.finditer(r'^module\s+(\S+)', text, re.M):
                name = m.group(1)
                if name in seen_modules:                  # same name, same text: drop the copy
                    text = re.sub(r'^module\s+%s\b.*?^endmodule\s*' % re.escape(name), '', text, count=1,
                                  flags=re.S | re.M)
                seen_modules.add(name)
            result.append(sanitize(text))
            conn = ', '.join('.%s(%s)' % (n if n.startswith('\\') else n, sp) for n, sp, d, r in named)
            cond = ' && '.join('%s == %s' % (sp, ("%d'd%d" % (int(k[3:]), v)) if k.startswith('vec')
                                             else str(v)) for (sp, n, k), v in zip(gens, values)) or '1'
            branches.append((cond, '%s u (%s);' % (unit, conn)))
        ptype = lambda k: 'integer' if k == 'int' else ('bit' if k == 'bool' else '[%d:0]' % (int(k[3:]) - 1))
        pdecl = ' #(%s)' % ', '.join('parameter %s %s = 0' % (ptype(k), sp) for sp, n, k in gens) if gens else ''
        body = ''
        for i, (cond, inst) in enumerate(branches):
            body += '    %sif (%s) begin : g%d\n      %s\n    end\n' % ('else ' if i else '', cond, i, inst)
        result.append('module %s%s (%s);\n  generate\n%s  endgenerate\nendmodule\n' % (
            e, pdecl, ', '.join(decl(d, r, sp) for n, sp, d, r in named), body))
        print('%-18s %d set(s) of generics' % (e, len(sets)))
    open(out_path, 'w').write('\n'.join(result))
    print('wrote %s' % out_path)


main()
