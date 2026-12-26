#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write random GLSL shaders with branches, loops and switches: gen.py DIR.

They exist to compare two builds of a shader compiler, not to compute anything. Conditions come
from buffers, push constants (the same for all invocations) and the invocation (different), so
that no branch can be decided at compile time. The same call always writes the same files."""
import pathlib, random, sys

HEAD = """layout(set=0,binding=0) buffer B {{ uint d[]; }} b;
layout(push_constant) uniform P {{ uint p[16]; }};
void main() {{
  uint seed = {seed};
{decl}"""


class Gen:
    def __init__(self, rnd, budget, seed):
        self.r, self.left, self.seed, self.n, self.out = rnd, budget, seed, 0, []

    def emit(self, depth, text):
        self.out.append("  " * depth + text)

    def var(self):
        return f"v{self.r.randrange(12)}"

    def value(self):
        r, v = self.r, self.var
        return r.choice([
            lambda: f"{v()} * {v()} + {r.randrange(1, 999)}u", lambda: f"({v()} ^ {v()}) >> {r.randrange(1, 9)}",
            lambda: f"b.d[{v()} & 1023u]", lambda: f"p[{r.randrange(16)}] + {v()}",
            lambda: f"floatBitsToUint(uintBitsToFloat({v()}) * {r.random():.3f} + uintBitsToFloat({v()}))",
            lambda: f"({v()} < {v()}) ? {v()} : {v()}", lambda: f"bitCount({v()}) + findMSB({v()})",
            lambda: f"uint(sqrt(float({v()} & 65535u)) + sin(float({v()})))"])()

    def cond(self):
        r, v = self.r, self.var
        return r.choice([
            lambda: f"p[{r.randrange(16)}] > {r.randrange(99)}u", lambda: f"(p[{r.randrange(16)}] & {1 << r.randrange(9)}u) != 0u",
            lambda: f"{v()} > {v()}", lambda: f"({v()} & {1 << r.randrange(9)}u) == 0u",
            lambda: f"b.d[{v()} & 255u] != {v()}", lambda: f"{v()} < {v()} && {v()} != 3u"])()

    def simple(self, depth):
        r = self.r
        if r.random() < 0.3:
            self.emit(depth, f"b.d[{self.var()} & 1023u] {r.choice(['=', '+='])} {self.var()};")
        else:
            self.emit(depth, f"{self.var()} = {self.value()};")

    def body(self, depth, loop, most):
        for _ in range(self.r.randrange(1, 4)):
            self.simple(depth)
        for _ in range(self.r.randrange(most + 1)):
            self.node(depth, loop)
        self.simple(depth)

    def node(self, depth, loop):
        if self.left <= 0 or depth > 12:
            return self.simple(depth)
        self.left -= 1
        r, kind = self.r, self.r.random()
        if loop and kind < 0.15:
            self.emit(depth, f"if ({self.cond()}) {{ {self.var()} = {self.value()}; {r.choice(['break', 'continue'])}; }}")
        elif kind < 0.45:
            self.emit(depth, f"if ({self.cond()}) {{"); self.body(depth + 1, loop, 2); self.emit(depth, "}")
        elif kind < 0.7:
            self.emit(depth, f"if ({self.cond()}) {{"); self.body(depth + 1, loop, 2)
            self.emit(depth, "} else {"); self.body(depth + 1, loop, 2); self.emit(depth, "}")
        elif kind < 0.88:
            i = self.n = self.n + 1
            self.emit(depth, f"for (uint i{i} = 0u; i{i} < {r.choice(['p[%d]' % r.randrange(16), '(' + self.var() + ' & 31u)'])}; i{i}++) {{")
            self.body(depth + 1, True, 3); self.emit(depth, "}")
        else:
            self.emit(depth, f"switch ({self.var()} & 7u) {{")
            for case in range(r.randrange(2, 5)):
                self.emit(depth, f"case {case}u: {{"); self.body(depth + 1, False, 1)
                self.emit(depth, "}" if r.random() < 0.3 else "} break;")
            self.emit(depth, f"default: {self.var()} = {self.value()};"); self.emit(depth, "}")

    def main(self):
        decl = "".join(f"  uint v{i} = seed * {2 * i + 3}u ^ {'p[%d]' % i if i % 3 == 0 else 'b.d[(seed + %du) & 1023u]' % i};\n" for i in range(12))
        while self.left > 0:
            self.node(1, False); self.simple(1)
        end = "  b.d[seed & 1023u] = " + " ^ ".join(f"v{i}" for i in range(12)) + ";\n"
        return HEAD.format(seed=self.seed, decl=decl) + "\n".join(self.out) + "\n" + end


def main():
    out = pathlib.Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
    sizes = [1, 2, 3, 5, 8, 12, 20, 30, 50, 80] * 8 + [150, 250, 400] * 5 + [700, 1000] * 3 + [1800, 1800]
    for n, size in enumerate(sizes):
        g = Gen(random.Random(1000 + n), size, "gl_GlobalInvocationID.x + 7u * gl_LocalInvocationIndex")
        local = random.Random(n).choice(["1", "8, local_size_y=8", "64"])
        (out / f"c{n:03}_{size}.comp").write_text(f"#version 460\nlayout(local_size_x={local}) in;\n{g.main()}}}\n")
    for n, size in enumerate([1, 4, 10, 30, 80, 200] * 3):
        g = Gen(random.Random(5000 + n), size, "uint(gl_FragCoord.x) * 31u + uint(gl_FragCoord.y)")
        extra = "  if ((v3 & 1u) == 0u) discard;\n" if n % 2 else ""
        (out / f"f{n:03}_{size}.frag").write_text("#version 460\nlayout(location=0) in vec4 c; layout(location=0) out vec4 o;\n"
            f"{g.main()}{extra}  o = c * vec4(dFdx(float(v1)), float(v2), uintBitsToFloat(v4), 1.0);\n}}\n")
    for n, size in enumerate([1, 4, 10, 30, 80, 200]):
        g = Gen(random.Random(9000 + n), size, "gl_LaunchIDEXT.x * 131u + gl_LaunchIDEXT.y")
        trace = ("  for (uint k = 0u; k < p[5]; k++) { traceRayEXT(as, 0u, 255u, 0, 0, 0, vec3(float(v1), float(k), 0.0), 0.01, vec3(0.0, 1.0, float(v2)), 99.0, 0);\n"
                 "    v5 += pay; if (v5 > v7) break; }\n  b.d[v5 & 1023u] = v1 + v9;\n")
        (out / f"r{n:03}_{size}.rgen").write_text("#version 460\n#extension GL_EXT_ray_tracing : require\n"
            "layout(set=0,binding=1) uniform accelerationStructureEXT as; layout(location=0) rayPayloadEXT uint pay;\n" + g.main() + trace + "}\n")
    # Only for the measurement of memory, they take long.
    big = out.with_name(out.name + "_big"); big.mkdir(exist_ok=True)
    for n, size in enumerate([3000, 4500, 6000]):
        g = Gen(random.Random(700 + n), size, "gl_GlobalInvocationID.x")
        (big / f"c9{n:02}_{size}.comp").write_text(f"#version 460\nlayout(local_size_x=8, local_size_y=8) in;\n{g.main()}}}\n")
    (out / "quad.vert").write_text("#version 460\nlayout(location=0) out vec4 c;\nvoid main() { gl_Position = vec4(gl_VertexIndex & 1, gl_VertexIndex >> 1, 0, 1); c = gl_Position * 0.5; }\n")
    (out / "a.rmiss").write_text("#version 460\n#extension GL_EXT_ray_tracing : require\nlayout(location=0) rayPayloadInEXT uint pay;\nvoid main() { pay = pay * 3u + 1u; }\n")
    (out / "a.rchit").write_text("#version 460\n#extension GL_EXT_ray_tracing : require\nlayout(set=0,binding=0) buffer B { uint d[]; } b;\nlayout(location=0) rayPayloadInEXT uint pay;\nvoid main() { if ((pay & 1u) == 0u) pay += b.d[gl_PrimitiveID & 1023]; else pay ^= uint(gl_HitTEXT); }\n")


main()
