#version 450
layout(location = 0) in vec4 pos;
layout(location = 0) out vec4 c;
layout(push_constant) uniform P { vec4 off; vec4 tint; };
#ifdef XFB
layout(xfb_buffer = 0, xfb_stride = 16, xfb_offset = 0) out gl_PerVertex { vec4 gl_Position; };
#endif
void main() { gl_Position = pos + off + vec4(gl_InstanceIndex, gl_VertexIndex, 0, 0); c = tint; }
