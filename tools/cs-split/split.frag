#version 450
layout(location = 0) in vec4 c;
layout(location = 0) out vec4 o;
layout(set = 0, binding = 0) uniform U { vec4 u; };
layout(push_constant) uniform P { vec4 off; vec4 tint; };
#ifdef B
layout(early_fragment_tests) in;
void main() { o = c * u.yxwz - tint; }
#else
void main() { if (c.x > u.w) discard; o = c + u; }
#endif
