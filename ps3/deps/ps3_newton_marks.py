#!/usr/bin/env python3
"""PS3 bring-up: record the last Newton functions entered, for the hang watchdog.

Newton hangs inside its first NewtonUpdate on a real PS3 (not in RPCS3). This
inserts a cheap breadcrumb (a pointer store into a 16-entry ring) at the top
of every plain function definition in Newton's core/ and physics/ sources.

The hang is fixed (FPSCR), and the marks cost a store-reload stall per call, so
they compile to nothing unless Newton is built with -DDG_PS3_MARKS.
"""
import pathlib, re, sys

root = pathlib.Path(sys.argv[1])
defn = re.compile(r'^[A-Za-z_][\w:<>,\*& ]*?\b(\w+)::(~?\w+)\s*\(.*\)\s*(const)?\s*$')
total = 0
for sub in ("core", "physics"):
    for p in sorted((root / sub).glob("*.cpp")):
        lines = p.read_text(errors="replace").split("\n")
        out, n = [], 0
        for i, l in enumerate(lines):
            out.append(l)
            if l.strip() == "{" and i > 0 and not l.startswith((" ", "\t")):
                m = defn.match(lines[i - 1])
                if m and not lines[i - 1].rstrip().endswith(";"):
                    out.append('\tDG_PS3_MARK("%s::%s");' % (m.group(1), m.group(2)))
                    n += 1
        if n:
            p.write_text('#include "dgPs3Marks.h"\n' + "\n".join(out))
            total += n
(root / "core" / "dgPs3Marks.h").write_text('''#pragma once
extern "C" {
	extern const char* volatile g_ps3NewtonRing[16];
	extern volatile unsigned int g_ps3NewtonIdx;
}
#ifdef DG_PS3_MARKS
#define DG_PS3_MARK(s) do { g_ps3NewtonRing[(g_ps3NewtonIdx++) & 15] = (s); } while(0)
#else
#define DG_PS3_MARK(s) do { } while(0)
#endif
''')
with open(root / "core" / "dgTypes.cpp", "a") as f:
    f.write('\nextern "C" {\n\tconst char* volatile g_ps3NewtonRing[16];\n\tvolatile unsigned int g_ps3NewtonIdx = 0;\n}\n')
print(f"newton marks: {total} functions")

# A mesh shape is built in arrays that fit the worst case, and kept there: in a
# big map that was more than half of its 40 MB. Move it to arrays that fit.
p = root / "core" / "dgAABBPolygonSoup.cpp"
s = p.read_text(errors="replace")
old = "\tm_vertexCount = extraVertexCount + builder.m_normalCount + builder.m_vertexCount;\n"
assert s.count(old) == 1
s = s.replace(old, old + """
	if (m_nodesCount < builder.m_faceCount) {
		void* const nodes = dgMallocStack (sizeof (dgAABBTree) * m_nodesCount);
		if (nodes) {
			memcpy (nodes, m_aabb, sizeof (dgAABBTree) * m_nodesCount);
			dgFreeStack (m_aabb);
			m_aabb = nodes;
		}
	}
	dgFloat32* const vertices = (dgFloat32*) dgMallocStack (sizeof (dgTriplex) * m_vertexCount);
	if (vertices) {
		memcpy (vertices, m_localVertex, sizeof (dgTriplex) * m_vertexCount);
		dgFreeStack (m_localVertex);
		m_localVertex = vertices;
	}
""")
p.write_text(s)
print("mesh shapes give back their spare memory")
