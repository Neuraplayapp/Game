#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec3 inColor;

layout(location = 0) out vec3 outColor;

void main()
{
    // Vertex positions are already in normalized device coordinates.
    gl_Position = vec4(inPosition, 0.0, 1.0);
    outColor = inColor;
}
