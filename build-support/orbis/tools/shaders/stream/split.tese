#version 450
layout(triangles, equal_spacing, ccw) in;
layout(location = 0) in vec4 colour_in[];
layout(location = 0) out vec4 colour;
void main()
{
   vec3 t = gl_TessCoord;
   gl_Position = t.x * gl_in[0].gl_Position + t.y * gl_in[1].gl_Position + t.z * gl_in[2].gl_Position;
   colour = t.x * colour_in[0] + t.y * colour_in[1] + t.z * colour_in[2];
}
