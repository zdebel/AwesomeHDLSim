#!/usr/bin/env python3
"""Prototype: VHDL entities in a Verilog design, for a simulator that reads Verilog only.

    bridge.py config.json out.v

GHDL turns an entity into Verilog (`ghdl --synth --out=verilog`), but for one set of generics at
a time, with the names as declared, and Verilog cannot hand it parameters. For every entity the
bridge writes a Verilog module of the same name with parameters and ports as the Verilog code
uses them; it chooses among the syntheses with `generate if`. Which sets of parameters occur is
found by Verilator: it elaborates the design, and where no synthesis is known yet the module
instantiates an empty `<entity>__probe` whose parameters show in the output (--json-only). That
is repeated until nothing new turns up, so a VHDL entity inside a Verilog module that is inside
a VHDL entity is found too. The Verilog sources are not changed.

VHDL that instantiates Verilog: GHDL leaves an instance of a component that has no entity as an
instance of a module of that name. Its names (module, ports, parameters) are put into the spelling
of the Verilog module afterwards.

The config:
  ghdl:      {"std": "93", "flags": [...], "files": [VHDL in analysis order]}
  verilog:   [Verilog sources, the whole design except the VHDL]
  verilator: [options for the elaboration, e.g. --top-module]
  entities:  [VHDL entities that Verilog instantiates]
  interface: path of the program that reads the VHDL interfaces (interface.cpp)
or, for a design with a VHDL top: {"ghdl": ..., "vhdl_top": {"entity": "pair", "generics": {"W": "10"}}}
"""
import collections, json, os, re, subprocess, sys, tempfile

GHDL = os.path.expanduser('~/tools/oss-cad-suite/bin/ghdl')
VERILATOR = os.path.expanduser('~/tools/oss-cad-suite/bin/verilator')
KEYWORDS = {'break', 'continue', 'return', 'do', 'const', 'var', 'type', 'class', 'new', 'null',
            'this', 'super', 'local', 'static', 'package', 'program', 'interface', 'logic', 'bit',
            'byte', 'int', 'string', 'event', 'final', 'with', 'wait', 'unique', 'priority',
            'ref', 'union', 'struct', 'enum', 'virtual', 'void', 'task', 'function', 'cover',
            'property', 'sequence', 'randomize', 'solve', 'let', 'alias', 'bind', 'checker'}


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('failed: %s\n%s' % (' '.join(cmd), (r.stderr + r.stdout)[-2000:]))
    return r


def ghdl_synth(cfg, entity, generics):
    g = cfg['ghdl']
    cmd = [GHDL, '--synth', '--std=' + g['std']] + g['flags'] + ['--out=verilog']
    cmd += ['-g%s=%s' % kv for kv in generics] + g['files'] + ['-e', entity]
    return run(cmd).stdout


def strip_comments(t):
    return re.sub(r'//[^\n]*|/\*.*?\*/', ' ', t, flags=re.S)


def group(text, i):
    """The index after the parenthesis that opens at text[i]."""
    depth = 0
    for k in range(i, len(text)):
        depth += text[k] == '('
        depth -= text[k] == ')'
        if depth == 0:
            return k + 1
    return len(text)


def spellings(verilog_texts, entity):
    """How the Verilog code spells the module, its ports and parameters."""
    module, ports, params = None, {}, {}
    pat = re.compile(r'(?<![\w.$])(%s)\b\s*(#\s*\()?' % re.escape(entity), re.I)
    for raw in verilog_texts:
        t = strip_comments(raw)
        for m in pat.finditer(t):
            i = m.end()
            if m.group(2):
                j = group(t, i - 1)
                for n in re.findall(r'\.\s*(\w+)\s*\(', t[i - 1:j]):
                    params.setdefault(n.lower(), n)
                i = j
            m2 = re.match(r'\s*(\w+)\s*(\[[^\]]*\])?\s*\(', t[i:])
            if not m2 or m2.group(1) in ('module', 'begin', 'end'):
                continue
            module = module or m.group(1)
            i += m2.end() - 1
            j = group(t, i)
            for n in re.findall(r'\.\s*(\w+)\s*\(', t[i:j]):
                ports.setdefault(n.lower(), n)
    return module, ports, params


def verilog_modules(verilog_texts):
    """name -> (ports, parameters), each by lower case name, from the module headers."""
    mods = {}
    for raw in verilog_texts:
        t = strip_comments(raw)
        for m in re.finditer(r'\bmodule\s+(\w+)\s*', t):
            i = m.end()
            params, ports = {}, {}
            if t[i:i + 1] == '#':
                i = t.index('(', i)
                j = group(t, i)
                for item in re.split(r',(?![^\[]*\])', t[i + 1:j - 1]):
                    ids = re.findall(r'\w+', re.sub(r'\[[^\]]*\]', ' ', item.split('=')[0]))
                    if ids:
                        params[ids[-1].lower()] = ids[-1]
                i = j
            while t[i:i + 1].isspace():
                i += 1
            if t[i:i + 1] == '(':
                j = group(t, i)
                for item in t[i + 1:j - 1].split(','):
                    ids = re.findall(r'\w+', re.sub(r'\[[^\]]*\]', ' ', item))
                    if ids:
                        ports[ids[-1].lower()] = ids[-1]
            mods[m.group(1).lower()] = (m.group(1), ports, params)
    return mods


def respell(expr, mapping):
    """Names of generics in an expression, in the spelling of the Verilog code."""
    return re.sub(r'[A-Za-z_]\w*', lambda m: mapping.get(m.group(0).lower(), m.group(0)), expr)


def param_decl(g, spelling, mapping):
    n = spelling
    default = respell(g['default'], mapping) if g['default'] else None
    k = g['kind']
    if k == 'int':
        return 'parameter integer %s = %s' % (n, default or '0')
    if k in ('bool', 'bit'):
        return 'parameter bit %s = %s' % (n, default or '1\'b0')
    if k == 'vector':
        hi, lo = respell(g['range'], mapping).split(':')
        return 'parameter [%s:%s] %s = %s' % (hi, lo, n, default or '0')
    if k == 'string':
        return 'parameter string %s = %s' % (n, default or '""')
    sys.exit('generic %s of kind %s cannot be set from Verilog' % (g['name'], k))


def port_decl(p, name, mapping):
    rng = respell(p['range'], mapping) if p['range'] else ''
    return '%s %s%s' % ('output' if p['out'] else 'input', '[%s] ' % rng if rng else '', name)


def const_value(name):
    """(value, width) of a constant of the Verilator tree: 32'h3, 64'sh9, "text"."""
    m = re.match(r"(\d+)'s?h([0-9a-fA-F_]+)$", name)
    if m:
        return int(m.group(2).replace('_', ''), 16), int(m.group(1))
    if name.startswith('"') or name.startswith('\\"'):       # the quotes come escaped
        return name.replace('\\"', '"').strip('"'), 0
    return name, 0


def ghdl_value(kind, value, width):
    if kind == 'int':
        v = int(value)
        return str(v - (1 << 32) if width == 32 and v >= 1 << 31 else v)       # a negative integer
    if kind == 'bool':
        return 'true' if int(value) else 'false'
    if kind == 'bit':
        return "'%d'" % int(value)
    if kind == 'vector':
        return format(int(value), '0%db' % width)
    return str(value)


def sv_literal(kind, value, width):
    if kind == 'int':
        return str(int(value))
    if kind in ('bool', 'bit'):
        return "1'b%d" % int(value)
    if kind == 'vector':
        return "%d'd%d" % (width, int(value))
    return '"%s"' % value


def fix_instances(text, vmods):
    """Instances of Verilog modules in synthesized text: the spelling of the module itself."""
    out, pos = [], 0
    pat = re.compile(r'(?<![\w.$\\])(\w+)\b(\s*#\s*\()?')
    for m in pat.finditer(text):
        if m.start() < pos or m.group(1).lower() not in vmods:
            continue
        name, ports, params = vmods[m.group(1).lower()]
        i = m.end()
        start = i
        if m.group(2):
            j = group(text, i - 1)
            chunk = re.sub(r'\.\s*(\w+)\s*\(',
                           lambda x: '.%s(' % params.get(x.group(1).lower(), x.group(1)), text[i - 1:j])
            text = text[:i - 1] + chunk + text[j:]
            i = i - 1 + len(chunk)
        m2 = re.match(r'\s*(\w+|\\\S+\s)\s*\(', text[i:])
        if not m2:
            continue
        i += m2.end() - 1
        j = group(text, i)
        chunk = re.sub(r'\.\s*(\w+)\s*\(',
                       lambda x: '.%s(' % ports.get(x.group(1).lower(), x.group(1)), text[i:j])
        text = text[:i] + chunk + text[j:]
        text = text[:m.start()] + name + text[m.start() + len(m.group(1)):]
        pos = i + len(chunk)
    return text


def sanitize(text):
    for k in KEYWORDS:
        text = re.sub(r'(?<![\w$\\])%s(?![\w$])' % k, k + '_v', text)
    return text


def rename_top(text, entity, unit):
    return re.sub(r'^module\s+(\\\S+\s|%s)\b' % re.escape(entity), 'module ' + unit, text, count=1,
                  flags=re.M | re.I)


def main():
    cfg = json.load(open(sys.argv[1]))
    out_path = sys.argv[2]

    if 'vhdl_top' in cfg:                       # the whole design is VHDL
        t = cfg['vhdl_top']
        text = ghdl_synth(cfg, t['entity'], list(t.get('generics', {}).items()))
        vmods = verilog_modules([open(f).read() for f in cfg.get('verilog', [])])
        open(out_path, 'w').write(fix_instances(sanitize(text), vmods))
        print('wrote %s (the top %s)' % (out_path, t['entity']))
        return

    entities = cfg['entities']
    verilog_texts = [open(f).read() for f in cfg['verilog']]
    vmods = verilog_modules(verilog_texts)
    # the ports that the Verilog code connects by name: others of a type Verilog cannot say are left out
    args = []
    for e in entities:
        _, ports_sp, _ = spellings(verilog_texts, e)
        args.append('%s=%s' % (e, ','.join(ports_sp)) if ports_sp else e)
    cli = run([cfg['interface']] + cfg['ghdl']['files'] + ['--'] + args)
    ifaces = json.loads(cli.stdout)

    # names and parameters as the Verilog code spells them
    info = {}
    for e in entities:
        module, ports_sp, params_sp = spellings(verilog_texts, e)
        i = ifaces[e]
        gens = i['generics']
        info[e] = {
            'module': module or e,
            'ports': [(p, ports_sp.get(p['name'].lower(), p['name'])) for p in i['ports']],
            'gens': [(g, params_sp.get(g['name'].lower(), g['name'])) for g in gens],
            'mapping': {g['name'].lower(): params_sp.get(g['name'].lower(), g['name']) for g in gens}}

    sets = {e: collections.OrderedDict() for e in entities}   # entity -> {values: unit text}
    for e in entities:
        if not info[e]['gens']:
            sets[e][()] = None
    synthesized = {}
    seen_modules = set()

    def unit_text(e, values, index):
        key = (e, values)
        if key in synthesized:
            return synthesized[key]
        gens = info[e]['gens']
        generics = [(g['name'], ghdl_value(g['kind'], v, w)) for (g, sp), (v, w) in zip(gens, values)]
        text = ghdl_synth(cfg, e, generics)
        unit = '%s__s%d' % (e, index)
        text = rename_top(text, e, unit)
        for m in list(re.finditer(r'^module\s+(\S+)', text, re.M)):
            name = m.group(1)
            if name == unit:
                continue
            if name in seen_modules:           # the same name, the same text
                text = re.sub(r'^module\s+%s\b.*?^endmodule\s*' % re.escape(name), '', text, count=1,
                              flags=re.S | re.M)
            seen_modules.add(name)
        text = fix_instances(sanitize(text), vmods)
        synthesized[key] = (unit, text)
        return synthesized[key]

    def emit(final_probe):
        out = ['// Generated by experiments/vhdl_bridge/bridge.py: VHDL entities as Verilog.\n']
        for e in entities:
            d = info[e]
            name = d['module']
            pdecl = ', '.join(param_decl(g, sp, d['mapping']) for g, sp in d['gens'])
            ports = ', '.join(port_decl(p, sp, d['mapping']) for p, sp in d['ports'])
            hdr = '%s%s (%s)' % (name, ' #(%s)' % pdecl if pdecl else '', ports)
            conn = lambda: ', '.join('.%s(%s)' % (p['name'], sp) for p, sp in d['ports'])
            if final_probe:     # empty modules whose parameters Verilator reports
                out.append('module %s_probe%s (%s);\nendmodule\n' % (
                    name, ' #(%s)' % pdecl if pdecl else '', ports))
            body = ''
            for i, (values, ut) in enumerate(sets[e].items()):
                unit, text = unit_text(e, values, i)
                out.append(text)
                cond = ' && '.join('%s == %s' % (sp, sv_literal(g['kind'], v, w))
                                   for (g, sp), (v, w) in zip(d['gens'], values)) or '1'
                body += '    %sif (%s) begin : g%d\n      %s u (%s);\n    end\n' % (
                    'else ' if i else '', cond, i, unit, conn())
            pconn = ', '.join('.%s(%s)' % (sp, sp) for g, sp in d['gens'])
            if final_probe:
                tail = '%s begin : probe\n      %s_probe%s u (%s);\n    end\n' % (
                    'else' if body else 'if (1)', name, ' #(%s)' % pconn if pconn else '',
                    ', '.join('.%s(%s)' % (sp, sp) for p, sp in d['ports']))
            else:
                tail = '%s begin : g_none\n      $error("no VHDL synthesis of %s for these parameters");\n    end\n' % (
                    'else' if body else 'if (1)', e)
            out.append('module %s%s (%s);\n  generate\n%s    %s  endgenerate\nendmodule\n' % (
                name, ' #(%s)' % pdecl if pdecl else '', ports, body, tail))
        return '\n'.join(out)

    for iteration in range(12):
        with tempfile.TemporaryDirectory() as d:
            probe = os.path.join(d, 'probe.v')
            open(probe, 'w').write(emit(True))
            open('probe_debug.v', 'w').write(open(probe).read())
            run([VERILATOR, '--json-only', '--Mdir', d, '-Wno-fatal', '-Wno-lint', '-Wno-style'] +
                cfg['verilator'] + cfg['verilog'] + [probe])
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
        found = 0
        probes = {info[e]['module'] + '_probe': e for e in entities}   # Verilator escapes a double underscore
        for m in collect(tree, lambda n: n.get('type') == 'MODULE', []):
            e = probes.get((m.get('origName') or '').replace('___05F', '_'))
            if not e:
                continue
            values = {}
            for p in collect(m, lambda n: n.get('type') == 'VAR' and n.get('isParam'), []):
                c = collect(p, lambda n: n.get('type') == 'CONST', [])
                if c:
                    values[p['name'].lower()] = const_value(c[0]['name'])
            key = tuple(values.get(sp.lower(), (0, 0)) for g, sp in info[e]['gens'])
            if key not in sets[e]:
                sets[e][key] = None
                found += 1
                if os.environ.get('BRIDGE_VERBOSE'):
                    print('  %s%s' % (e, [v for v, w in key]))
        if not found:
            break
        print('round %d: %d new set(s) of generics' % (iteration, found))
    else:
        sys.exit('the sets of generics do not settle')

    open(out_path, 'w').write(emit(False))
    for e in entities:
        print('%-18s %d set(s) of generics' % (e, len(sets[e])))
    print('wrote %s' % out_path)


main()
