#!/usr/bin/env python3
"""Write the pages of the documentation site: the guides, and the reference from the comments in the headers.

    doc/site/generate.py <output folder>

Doxygen reads the headers, this turns its XML into one Markdown page per header, and mkdocs renders them. pages.py has
the list of pages. Then: mkdocs build -f <output folder>/mkdocs.yml
"""

import hashlib
import html
import os
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

import pages

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SOURCE = 'https://github.com/pcsx-redux/nugget/blob/main/'
TREE = 'https://github.com/pcsx-redux/nugget/tree/main/'
ADDRESS = 'https://pcsx-redux.github.io/nugget/'
WIDTH = 84


def slug(text):
    return re.sub(r'[^a-z0-9]+', '-', text.lower()).strip('-')


def page_of(header):
    name = os.path.splitext(header)[0]
    return 'reference/%s.md' % slug(name[len('psyqo/'):] if name.startswith('psyqo/') else os.path.basename(name))


def is_internal(name):
    """Names that a program has no business with, and what has none."""
    return not name or any('nternal' in part or part.startswith('@') for part in name.split('::'))


# The code of declarations.


def flat(element):
    return ' '.join(''.join(element.itertext()).split()) if element is not None else ''


def tidy(code):
    """Doxygen puts spaces inside angle brackets, and none after a reference mark."""
    code = re.sub(r'<\s+', '<', code)
    # But not those around a comparison.
    code = re.sub(r'\s+>(?!=|\s+\d)', '>', code)
    code = re.sub(r'([\w>])\s*(&&|&|\*+)\s*(?=\w)', r'\1\2 ', code)
    code = re.sub(r'([\w>])\s+(&&|&|\*)', r'\1\2', code)
    code = re.sub(r',(?=\S)', ', ', code)
    return code


def template_line(element):
    params = element.find('templateparamlist')
    if params is None:
        return []
    out = []
    for p in params.findall('param'):
        text = tidy(flat(p.find('type')))
        name = flat(p.find('declname'))
        if name and not re.search(r'\b%s$' % re.escape(name), text):
            text += ' ' + name
        if p.find('defval') is not None:
            text += ' = ' + tidy(flat(p.find('defval')))
        out.append(text)
    line = 'template <%s>' % ', '.join(out)
    requires = element.find('requiresclause')
    return [line] + (['    requires ' + tidy(flat(requires))] if requires is not None else [])


def split_arguments(args):
    """'(int a, F<b, c> d) const' -> ['int a', 'F<b, c> d'], ' const'"""
    depth, start, out = 0, 1, []
    for i, c in enumerate(args):
        if c in '(<[{':
            depth += 1
        elif c in ')>]}':
            depth -= 1
            if depth == 0:
                out.append(args[start:i].strip())
                return [a for a in out if a], args[i + 1:]
        elif c == ',' and depth == 1:
            out.append(args[start:i].strip())
            start = i + 1
    return [args], ''


# Doxygen's names for enums without one -> their code.
NAMELESS = {}
# The same for structs and unions -> their members.
NAMELESS_CLASSES = {}
# Class templates that need no arguments -> their header.
DEFAULTED = {}


def with_brackets(code, header):
    """Doxygen drops the <> of FixedPoint<>. Inside of the class itself it is not needed."""
    names = [name for name, where in DEFAULTED.items() if where != header]
    return re.sub(r'(?<!::)\b(%s)\b(?!\s*<|::|\()' % '|'.join(names), r'\1<>', code) if names else code


def is_deprecated(member):
    """Doxygen does not say it."""
    location = member.find('location')
    path = os.path.join(ROOT, location.get('file')) if location is not None else ''
    if not os.path.isfile(path):
        return False
    with open(path) as f:
        return '[[deprecated' in f.readlines()[line_of(member) - 1]


def declaration(member):
    header = member.find('location').get('file') if member.find('location') is not None else None
    lines = [with_brackets(line, header) for line in without_nameless(member)]
    return ['[[deprecated]]'] + lines if is_deprecated(member) else lines


def without_nameless(member):
    nameless = re.match(r'(union|struct) (?:[\w:]*::)?(@\w+)$', flat(member.find('type')))
    if nameless and nameless[2] in NAMELESS_CLASSES:
        body = ['    ' + line for m in NAMELESS_CLASSES[nameless[2]] for line in without_nameless(m)]
        end = '} %s;' % member.find('name').text
        one = ' '.join([nameless[1] + ' {'] + [l.strip() for l in body] + [end])
        return [one] if len(one) <= WIDTH - 8 else [nameless[1] + ' {'] + body + [end]
    return [re.sub(r'(enum|union|struct|class) (?:[\w:]*::)?(@\w+)', lambda m: NAMELESS.get(m[2], m[1] + ' { ... }'), line)
            for line in raw_declaration(member)]


def raw_declaration(member):
    kind = member.get('kind')
    # header_page() gives a namespace to the members that need it.
    name = member.get('namespace', '') + (member.find('name').text or '')
    lines = template_line(member)
    if kind == 'define':
        params = [flat(p.find('defname')) for p in member.findall('param')]
        value = flat(member.find('initializer'))
        text = '#define ' + name + ('(%s)' % ', '.join(params) if params else '')
        return [text + (' ' + value if value and len(value) < 60 else '')]
    if kind == 'enum':
        # Doxygen's own type for an enum without one is empty.
        under = flat(member.find('type'))
        nameless = is_nameless(member)
        head = 'enum ' + ('class ' if member.get('strong') == 'yes' else '') + ('' if nameless else name)
        values = []
        for v in member.findall('enumvalue'):
            values.append(v.find('name').text + (' ' + flat(v.find('initializer')) if v.find('initializer') is not None else ''))
        head = head.strip() + (' : ' + under if under else '')
        one = '%s { %s };' % (head, ', '.join(values))
        return [one] if len(one) <= WIDTH else [head + ' {'] + ['    %s,' % v for v in values] + ['};']
    kind_of = tidy(flat(member.find('type')))
    if kind == 'typedef':
        definition = flat(member.find('definition'))
        if definition.startswith('using') or '(*' not in definition:
            return lines + ['using %s = %s;' % (name, kind_of)]
        return lines + ['typedef %s %s%s;' % (kind_of, name, flat(member.find('argsstring')))]
    prefix = ''
    if member.get('static') == 'yes' and 'static' not in kind_of:
        prefix += 'static '
    if member.get('virt') in ('virtual', 'pure-virtual') and 'virtual' not in kind_of:
        prefix += 'virtual '
    if member.get('explicit') == 'yes' and 'explicit' not in kind_of:
        prefix += 'explicit '
    for word in ('constexpr', 'consteval'):
        if member.get(word) == 'yes' and word not in kind_of:
            prefix += word + ' '
    head = prefix + (kind_of + ' ' if kind_of else '') + name
    args = tidy(flat(member.find('argsstring')))
    if kind == 'variable':
        value = flat(member.find('initializer'))
        return lines + [head + args + (' ' + value if value and len(value) < 60 else '') + ';']
    one = head + args + ';'
    if len(one) <= WIDTH:
        return lines + [one]
    arguments, rest = split_arguments(args)
    pad = ' ' * (len(head) + 1) if len(head) < 40 else '    '
    out = head + '(' + ('' if len(head) < 40 else '\n    ')
    column = len(out) if len(head) < 40 else 4
    for i, a in enumerate(arguments):
        a += ')' + rest + ';' if i == len(arguments) - 1 else ', '
        if column + len(a) > WIDTH and column > len(pad):
            out = out.rstrip() + '\n' + pad
            column = len(pad)
        out += a
        column += len(a)
    return lines + out.split('\n')


# The text of comments, as Markdown.


class Text:
    def __init__(self, site, page):
        self.site, self.page = site, page

    def link(self, refid, text):
        target = self.site.links.get(refid)
        if not target:
            return text
        page, anchor = target
        # A class does not need links to itself.
        if page == self.page and (refid in self.site.members or not anchor):
            return text
        path = '' if page == self.page else os.path.relpath(page, os.path.dirname(self.page))
        return '[%s](%s%s)' % (text, path, '#' + anchor if anchor else '')

    @staticmethod
    def escape(text):
        return re.sub(r'([\\`*_\[\]#|])', r'\\\1', html.escape(re.sub(r'\s+', ' ', text), quote=False))

    def inline(self, element, code=False):
        out = [element.text or '' if code else self.escape(element.text or '')]
        for child in element:
            out.append(self.one(child, code))
            out.append(child.tail or '' if code else self.escape(child.tail or ''))
        return ''.join(out)

    def one(self, e, code):
        if e.tag == 'computeroutput':
            refs = e.findall('ref')
            text = '`%s`' % ' '.join(''.join(e.itertext()).split())
            return self.link(refs[0].get('refid'), text) if len(refs) == 1 else text
        if e.tag == 'ref':
            text = ''.join(e.itertext())
            return text if code else self.link(e.get('refid'), '`%s`' % text)
        if e.tag == 'ulink':
            return '[%s](%s)' % (self.inline(e), e.get('url'))
        if e.tag == 'emphasis':
            return '*%s*' % self.inline(e)
        if e.tag == 'bold':
            return '**%s**' % self.inline(e)
        if e.tag in ('ndash', 'mdash'):
            return '-'
        if e.tag == 'linebreak':
            return '  \n'
        if e.tag == 'sp':
            return ' '
        if e.tag in ('superscript', 'subscript'):
            return '<%s>%s</%s>' % (e.tag[:3], self.inline(e), e.tag[:3])
        raise SystemExit('generate.py: <%s> in a comment on %s: not known here' % (e.tag, self.page))

    def blocks(self, element, special):
        """Paragraphs, lists and code. The parameter lists and the like go to special."""
        out, text = [], []

        def flush():
            line = re.sub(r' *\n', '\n', re.sub(r'  +(?!\n)', ' ', ''.join(text))).strip()
            if line:
                out.append(line)
            text.clear()

        def walk(e):
            text.append(self.escape(e.text or ''))
            for child in e:
                if child.tag == 'para':
                    flush()
                    walk(child)
                    flush()
                elif child.tag in ('itemizedlist', 'orderedlist'):
                    flush()
                    out.append(self.items(child, special))
                elif child.tag == 'programlisting':
                    flush()
                    out.append(self.listing(child))
                elif child.tag == 'table':
                    flush()
                    out.append(self.table(child))
                elif child.tag == 'verbatim':
                    flush()
                    out.append('```\n%s\n```' % child.text.strip('\n'))
                elif child.tag in ('parameterlist', 'simplesect'):
                    flush()
                    special.append(child)
                elif child.tag in ('sect1', 'sect2', 'sect3', 'title', 'heading'):
                    flush()
                    walk(child)
                    flush()
                else:
                    text.append(self.one(child, False))
                text.append(self.escape(child.tail or ''))

        if element is not None:
            walk(element)
            flush()
        return out

    def items(self, element, special):
        mark = '- ' if element.tag == 'itemizedlist' else '1. '
        if mark == '1. ' and len(element.findall('listitem')) == 1:
            raise SystemExit('generate.py: a comment on %s has a line that starts with a number and a dot: "%s"'
                             % (self.page, flat(element)))
        out = []
        for item in element.findall('listitem'):
            body = '\n\n'.join(self.blocks(item, special))
            out.append(mark + body.replace('\n', '\n    '))
        return '\n'.join(out)

    def table(self, element):
        rows = ['| %s |' % ' | '.join(' '.join(self.blocks(cell, [])).replace('\n', ' ') for cell in row.findall('entry'))
                for row in element.findall('row')]
        return '\n'.join([rows[0], '|' + '---|' * len(element.find('row').findall('entry'))] + rows[1:])

    def listing(self, element):
        lines = []
        for line in element.findall('codeline'):
            text = ''
            for h in line.iter():
                if h.tag == 'sp':
                    text += ' '
                text += h.text or '' if h.tag != 'codeline' else ''
                if h is not line:
                    text += h.tail or ''
            lines.append(text.rstrip())
        return '```c++\n%s\n```' % '\n'.join(lines).strip('\n')

    def documentation(self, element):
        """The brief description, the rest, the parameters, and what is returned."""
        special = []
        out = self.blocks(element.find('briefdescription'), special)
        out += self.blocks(element.find('detaileddescription'), special)
        for s in special:
            if s.tag == 'parameterlist':
                rows = []
                for item in s.findall('parameteritem'):
                    names = ', '.join('`%s`' % flat(n) for n in item.iter('parametername'))
                    what = ' '.join(self.blocks(item.find('parameterdescription'), []))
                    rows.append('| %s | %s |' % (names, what.replace('\n', ' ')))
                title = {'param': 'Parameter', 'templateparam': 'Template parameter'}.get(s.get('kind'), 'Value')
                out.append('| %s | |\n|---|---|\n%s' % (title, '\n'.join(rows)))
            elif s.get('kind') == 'return':
                text = '\n\n'.join(self.blocks(s, []))
                # The comments start with the type, which is in the code above.
                kind = re.sub(r'^((static|inline|constexpr|consteval|virtual) )+', '', flat(element.find('type')))
                same = re.match(r'(`?%s(<>)?`?) (?=.)' % re.escape(self.escape(kind)), text) if kind else None
                out.append('**Returns** ' + (text[same.end():] if same else text))
            else:
                kind = {'warning': 'warning', 'attention': 'warning'}.get(s.get('kind'), 'note')
                body = '\n\n'.join(self.blocks(s, []))
                out.append('!!! %s\n\n    %s' % (kind, body.replace('\n', '\n    ')))
        return out


def documented(element):
    return bool(flat(element.find('briefdescription')) or flat(element.find('detaileddescription')) or
                any(documented(v) for v in element.findall('enumvalue')))


def is_defaulted(member):
    return bool(re.search(r'=\s*(default|delete)$', flat(member.find('argsstring'))))


def concept_code(definition):
    """Its lines as they are in the header. Doxygen leaves empty ones in place of the preprocessor's."""
    name = definition.find('compoundname').text
    code = ''.join(definition.find('initializer').itertext()).replace(name, short(name)).replace('= \n', '=\n')
    code = re.sub(r'^template<', 'template <', code).replace('=  ', '= ')
    return [line.rstrip() for line in (code.rstrip() + ';').split('\n') if line.strip()]


def line_of(element):
    location = element.find('location')
    return int(location.get('line') or 0) if location is not None else 0


def is_nameless(member):
    name = member.find('name').text
    return not name or name.startswith('@')


def is_field(member):
    """A variable of a class with a line about it, for the table of those."""
    return (member.get('kind') == 'variable' and member.get('static') != 'yes' and
            sum(len(list(member.find(part).iter('para'))) for part in ('briefdescription', 'detaileddescription')) == 1)


class Site:
    def __init__(self, xml, out):
        self.xml, self.out = xml, out
        self.links = {}  # Doxygen's id -> (page, anchor)
        self.listed = {h: (title, page_of(h)) for section in pages.REFERENCE.values() for title, h in section}
        assert len({page for _, page in self.listed.values()}) == len(self.listed), 'two headers with the same page'
        self.parts = {h: {'namespaces': [], 'classes': [], 'members': []} for h in self.listed}
        self.members = {}  # id of a class -> its public members
        self.files = {}  # id of a header -> its page
        self.read()

    def header_of(self, element):
        location = element.find('location')
        # What is declared in a header can have its body in a source file.
        for key in ('declfile', 'file'):
            f = location.get(key) if location is not None else None
            if f:
                f = pages.PART_OF.get(f, f)
                if f in self.listed:
                    return f
        return None

    def read(self):
        index = ET.parse(os.path.join(self.xml, 'index.xml')).getroot()
        seen = set()
        for compound in index.findall('compound'):
            if compound.get('kind') not in ('class', 'struct', 'union', 'namespace', 'file', 'concept'):
                continue
            path = os.path.join(self.xml, compound.get('refid') + '.xml')
            definition = ET.parse(path).getroot().find('compounddef')
            name = definition.find('compoundname').text
            last = (name or '').split('::')[-1]
            if last.startswith('@') and compound.get('kind') in ('struct', 'union'):
                NAMELESS_CLASSES[last] = sorted(definition.iter('memberdef'), key=line_of)
            if is_internal(name):
                continue
            kind = definition.get('kind')
            if kind == 'file' and self.header_of(definition):
                self.files[definition.get('id')] = (self.listed[self.header_of(definition)][1], '')
            if kind in ('namespace', 'file') and documented(definition):
                # The location of a file is itself, that of a namespace one of its headers.
                header = self.header_of(definition)
                if header:
                    self.parts[header]['namespaces'].append(definition)
            own = []
            for section in definition.findall('sectiondef'):
                for member in section.findall('memberdef'):
                    if member.get('prot') in ('private', 'package') or member.get('kind') == 'friend':
                        continue
                    if member.get('id') in seen:
                        continue
                    # Doxygen lists the members of a nameless struct in the outer one too.
                    if member.get('kind') == 'variable' and is_nameless(member):
                        continue
                    seen.add(member.get('id'))
                    if member.get('kind') == 'enum' and is_nameless(member):
                        NAMELESS[member.find('name').text] = ' '.join(l.strip() for l in declaration(member)).rstrip(';')
                    own.append(member)
            # The code of the variable has the whole enum.
            types = ' '.join(flat(m.find('type')) for m in own if m.get('kind') == 'variable')
            own = [m for m in own if m.get('kind') != 'enum' or not is_nameless(m) or
                   not m.find('name').text or m.find('name').text not in types]
            if kind in ('namespace', 'file'):
                for member in own:
                    header = self.header_of(member)
                    if header:
                        member.set('scope', name if kind == 'namespace' else '')
                        self.parts[header]['members'].append(member)
                continue
            header = self.header_of(definition)
            if header and definition.get('prot', 'public') == 'public' and '<' not in name:
                own.sort(key=line_of)
                params = definition.findall('templateparamlist/param')
                if params and all(p.find('defval') is not None for p in params):
                    DEFAULTED[short(name)] = header
                self.members[definition.get('id')] = own
                self.parts[header]['classes'].append(definition)
        for header, parts in self.parts.items():
            parts['classes'].sort(key=line_of)
            parts['members'].sort(key=line_of)
            self.anchors(header, parts)

    def anchors(self, header, parts):
        page = self.listed[header][1]
        used = set()

        def give(text):
            anchor = base = slug(text) or 'operator'
            n = 1
            while anchor in used:
                n += 1
                anchor = '%s-%d' % (base, n)
            used.add(anchor)
            return anchor

        for namespace in parts['namespaces']:
            self.links[namespace.get('id')] = (page, '')
        for definition in parts['classes']:
            name = short(definition.find('compoundname').text)
            anchor = give(name) if self.is_shown(definition) else ''
            self.links[definition.get('id')] = (page, anchor)
            groups = {}
            for m in self.members[definition.get('id')]:
                key = m.find('name').text or ''
                if documented(m) and not is_field(m) and key not in groups:
                    groups[key] = give(name + ' ' + key)
            for m in self.members[definition.get('id')]:
                self.links[m.get('id')] = (page, groups.get(m.find('name').text or '', anchor))
                for v in m.findall('enumvalue'):
                    self.links[v.get('id')] = self.links[m.get('id')]
        groups = {}
        for m in parts['members']:
            key = (m.get('scope'), m.find('name').text or '')
            if documented(m) and key not in groups:
                groups[key] = give(key[1])
        for m in parts['members']:
            key = (m.get('scope'), m.find('name').text or '')
            self.links[m.get('id')] = (page, groups.get(key, ''))
            for v in m.findall('enumvalue'):
                self.links[v.get('id')] = self.links[m.get('id')]

    def is_shown(self, definition):
        """Whether it has a part of its own on the page, and not only its code at the end."""
        return documented(definition) or any(documented(m) for m in self.members[definition.get('id')])

    # The pages.

    def write(self, path, text):
        path = os.path.join(self.out, 'pages', path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write(text.rstrip('\n') + '\n')

    def member_block(self, text, group, level):
        name = 'enum' if is_nameless(group[0]) else group[0].find('name').text
        anchor = self.links[group[0].get('id')][1]
        out = ['%s %s { #%s }' % ('#' * level, Text.escape(name), anchor)]
        # An overload without a description goes with the one before it.
        overloads = []
        for m in group:
            if overloads and not documented(m):
                overloads[-1].append(m)
            else:
                overloads.append([m])
        for overload in overloads:
            out.append('```c++\n%s\n```' % '\n'.join(l for m in overload for l in declaration(m)))
            for m in overload:
                out += text.documentation(m)
        for m in group:
            values = [v for v in m.findall('enumvalue') if documented(v)]
            if values:
                rows = ['| `%s` | %s |' % (v.find('name').text, ' '.join(text.documentation(v)).replace('\n', ' '))
                        for v in values]
                out.append('| Value | |\n|---|---|\n' + '\n'.join(rows))
        return out

    def member_blocks(self, text, members, level):
        groups, bare = {}, []
        described = {(m.get('scope'), m.find('name').text) for m in members if documented(m)}
        for m in members:
            key = (m.get('scope'), m.find('name').text)
            if key in described and (documented(m) or not is_defaulted(m)):
                groups.setdefault(key, []).append(m)
            else:
                bare.append(m)
        out = []
        for group in groups.values():
            out += self.member_block(text, group, level)
        return out, bare

    def bare_block(self, bare, title):
        if not bare:
            return []
        code = '\n'.join('\n'.join(declaration(m)) for m in bare)
        return ['??? abstract "%s"\n\n    ```c++\n    %s\n    ```' % (title, code.replace('\n', '\n    '))]

    def class_block(self, text, definition, alone):
        name = definition.find('compoundname').text
        out = [] if alone else ['## %s { #%s }' % (Text.escape(short(name)), self.links[definition.get('id')][1])]
        if definition.get('kind') == 'concept':
            out.append('```c++\n%s\n```' % '\n'.join(concept_code(definition)))
            return out + text.documentation(definition)
        bases = ['%s %s' % (b.get('prot'), tidy(flat(b))) for b in definition.findall('basecompoundref')
                 if b.get('prot') == 'public' and not is_internal(flat(b))]
        head = '%s %s%s;' % (definition.get('kind'), name, ' : ' + ', '.join(bases) if bases else '')
        out.append('```c++\n%s\n```' % '\n'.join(template_line(definition) + [head]))
        out += text.documentation(definition)
        members = self.members[definition.get('id')]
        fields = [m for m in members if is_field(m)]
        if fields:
            code = [' '.join(l.strip() for l in declaration(m)).rstrip(';') for m in fields]
            rows = ['| `%s` | %s |' % (c.replace('|', '\\|'), ' '.join(text.documentation(m)))
                    for c, m in zip(code, fields)]
            out.append('| Field | |\n|---|---|\n' + '\n'.join(rows))
        blocks, bare = self.member_blocks(text, [m for m in members if m not in fields], 2 if alone else 3)
        return out + blocks + self.bare_block(bare, 'Other members')

    def header_page(self, header):
        title, page = self.listed[header]
        parts = self.parts[header]
        text = Text(self, page)
        out = ['# ' + title, '`#include "%s"` &nbsp; [source](%s)\n{ .include }' % (header, SOURCE + header)]
        described = []
        for namespace in parts['namespaces']:
            if namespace.get('kind') == 'namespace':
                described.append(namespace.find('compoundname').text)
                out.append('Namespace `%s`.' % described[-1])
            out += text.documentation(namespace)
        # Names on the page are full ones, but for those in the namespace that the page is about.
        for m in parts['members']:
            if m.get('scope') and m.get('scope') not in described and not is_nameless(m):
                m.set('namespace', m.get('scope') + '::')
        blocks, bare = self.member_blocks(text, parts['members'], 2)
        shown = [d for d in parts['classes'] if self.is_shown(d)]
        plain = [d for d in parts['classes'] if d not in shown]
        alone = self.alone(title, shown, blocks)
        for definition in shown:
            out += self.class_block(text, definition, alone)
        out += blocks
        code = []
        for definition in plain:
            if definition.get('kind') == 'concept':
                code += concept_code(definition)
                continue
            body = [l for m in self.members[definition.get('id')] for l in declaration(m)]
            name = definition.find('compoundname').text
            code += template_line(definition) + ['%s %s {' % (definition.get('kind'), name)]
            code += ['    ' + l for l in body] + ['};']
        code += [l for m in bare for l in declaration(m)]
        if code:
            body = '```c++\n%s\n```' % '\n'.join(code)
            if blocks or len(plain) < len(parts['classes']):
                out.append('??? abstract "Without a description"\n\n    ' + body.replace('\n', '\n    '))
            else:
                out.append(body)
        self.write(page, '\n\n'.join(out))
        return blocks or parts['classes'] or bare

    @staticmethod
    def alone(title, shown, blocks):
        """Whether the page is about one class, which then needs no heading of its own."""
        return len(shown) == 1 and not blocks and short(shown[0].find('compoundname').text) == title

    def reference(self):
        rows = []
        for section, entries in pages.REFERENCE.items():
            rows.append('## %s' % section)
            lines = []
            for title, header in entries:
                if not self.header_page(header):
                    raise SystemExit('generate.py: nothing to show from ' + header)
                lines.append('- [%s](%s): %s' % (title, os.path.basename(self.listed[header][1]), self.brief(header)))
            rows.append('\n'.join(lines))
        self.write('reference/index.md', '# Reference\n\nOne page per header, by subject.\n\n' + '\n\n'.join(rows))

    def brief(self, header):
        """One sentence for a header: that of its namespace, or of its first described class or function."""
        parts = self.parts[header]
        text = Text(self, 'reference/index.md')
        for e in (*parts['namespaces'], *parts['classes'], *parts['members']):
            blocks = text.blocks(e.find('briefdescription'), [])
            if blocks:
                return blocks[0]
        return '`%s`' % header

    def guides(self):
        where = {source: page for _, page, source in pages.GUIDES}
        by_address = {page[:-len('.md')] + '/': page for _, page in self.listed.values()}
        by_address['reference/'] = 'reference/index.md'
        by_address[''] = 'index.md'
        for title, page, source in pages.GUIDES:
            with open(os.path.join(ROOT, source)) as f:
                text = f.read()

            def target(link):
                if link.startswith(ADDRESS):
                    if link[len(ADDRESS):] not in by_address:
                        raise SystemExit('generate.py: %s links to %s, which is not a page' % (source, link))
                    return by_address[link[len(ADDRESS):]]
                if re.match(r'\w+:|#', link):
                    return link
                path, _, anchor = link.partition('#')
                full = os.path.normpath(os.path.join(os.path.dirname(source), path))
                if full in where:
                    return where[full] + ('#' + anchor if anchor else '')
                if full in self.listed:
                    return self.listed[full][1]
                if not os.path.exists(os.path.join(ROOT, full)):
                    raise SystemExit('generate.py: %s links to %s, which does not exist' % (source, link))
                base = TREE if os.path.isdir(os.path.join(ROOT, full)) else SOURCE
                return base + full + ('#' + anchor if anchor else '')

            pieces = re.split(r'(^```.*?^```$)', text, flags=re.M | re.S)
            for i in range(0, len(pieces), 2):
                pieces[i] = re.sub(r'(\]\()([^)\s]+)(\))', lambda m: m[1] + target(m[2]) + m[3], pieces[i])
            self.write(page, ''.join(pieces))

    def redirects(self):
        """Pages at the addresses that Doxygen's own site had, which are in posts and in search engines."""
        old = {i: self.links[i] for p in self.parts.values() for d in p['namespaces'] + p['classes']
               for i in [d.get('id')]}
        old.update(self.files)
        old.update(('md_' + source[:-len('.md')].replace('_', '__').replace('/', '_2'), (page, ''))
                   for _, page, source in pages.GUIDES if not source.endswith('README.md'))
        old['namespacepsyqo'] = ('reference/index.md', '')
        indexes = ('annotated', 'classes', 'files', 'namespaces', 'pages')
        old.update((name, ('reference/index.md', '')) for name in indexes)
        for name, (page, anchor) in old.items():
            # Doxygen spreads its files over folders by the last bytes of the MD5 sum of their names.
            digest = hashlib.md5(name.encode()).digest()
            folder = 'd%x/d%02x/' % (digest[14] & 15, digest[15]) if name not in indexes else ''
            to = ADDRESS + re.sub(r'(index)?\.md$', lambda m: '' if m[1] else '/', page) + ('#' + anchor if anchor else '')
            path = os.path.join(self.out, 'pages', folder + name + '.html')
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'w') as f:
                f.write('<!DOCTYPE html>\n<meta charset="utf-8">\n<title>Moved</title>\n<link rel="canonical" href="%s">\n'
                        '<meta http-equiv="refresh" content="0; url=%s">\n<a href="%s">This page has moved.</a>\n'
                        % (to, to, to))

    def configuration(self):
        shutil.copytree(os.path.join(HERE, 'theme'), os.path.join(self.out, 'pages', 'theme'), dirs_exist_ok=True)
        shutil.copy(os.path.join(HERE, 'index.md'), os.path.join(self.out, 'pages', 'index.md'))
        with open(os.path.join(HERE, 'mkdocs.yml')) as f:
            text = f.read()
        nav = ['nav:', '  - Home: index.md', '  - Guides:']
        nav += ['      - %s: %s' % (title, page) for title, page, _ in pages.GUIDES]
        nav += ['  - Reference:', '      - reference/index.md']
        for section, entries in pages.REFERENCE.items():
            nav.append('      - %s:' % section)
            nav += ['          - %s: %s' % (title, self.listed[header][1]) for title, header in entries]
        with open(os.path.join(self.out, 'mkdocs.yml'), 'w') as f:
            f.write(text + '\n' + '\n'.join(nav) + '\n')


def short(name):
    return re.sub(r'^psyqo::(paths::)?', '', name)


def check_list():
    known = {h for section in pages.REFERENCE.values() for _, h in section}
    known.update(pages.WITHOUT_PAGE, pages.PART_OF)
    for folder in pages.FOLDERS:
        for f in sorted(os.listdir(os.path.join(ROOT, folder))):
            header = folder + '/' + f
            if f.endswith(('.h', '.hh')) and header not in known:
                raise SystemExit('generate.py: %s is not in doc/site/pages.py' % header)


def doxygen(out):
    folders = sorted({h.split('/')[0] for section in pages.REFERENCE.values() for _, h in section} - {'common'})
    settings = {
        'PROJECT_NAME': 'nugget',
        'INPUT': ' '.join(folders + ['common/util', 'common/kernel', 'common/libc/xprintf.h']),
        'RECURSIVE': 'YES',
        'FILE_PATTERNS': '*.h *.hh *.cpp *.c',
        'EXCLUDE_PATTERNS': '*/examples/* */tools/* */tests/*',
        # The names in the comments and in the pages do not have it either.
        'STRIP_FROM_PATH': ROOT,
        'OUTPUT_DIRECTORY': out,
        'GENERATE_HTML': 'NO',
        'GENERATE_LATEX': 'NO',
        'GENERATE_XML': 'YES',
        'XML_PROGRAMLISTING': 'NO',
        'HAVE_DOT': 'NO',
        'QUIET': 'YES',
        'WARN_IF_UNDOCUMENTED': 'NO',
        # Words of the comments that are also the names of classes.
        'AUTOLINK_IGNORE_WORDS': 'Registers Voice',
        # Doxygen takes a percent sign before a word away, also from code: `%d` becomes d.
        'INPUT_FILTER': '"sed \'s/`%\\([^#0-9.]\\)/`%%\\1/g\'"',
        # What a program sees of what is conditional.
        'PREDEFINED': '__cplusplus=202002L __mips__=1',
    }
    text = '\n'.join('%s = %s' % s for s in settings.items())
    subprocess.run(['doxygen', '-'], input=text.encode(), cwd=ROOT, check=True)


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    out = os.path.abspath(sys.argv[1])
    check_list()
    shutil.rmtree(os.path.join(out, 'pages'), ignore_errors=True)
    os.makedirs(out, exist_ok=True)
    doxygen(out)
    site = Site(os.path.join(out, 'xml'), out)
    site.reference()
    site.guides()
    site.redirects()
    site.configuration()


if __name__ == '__main__':
    main()
