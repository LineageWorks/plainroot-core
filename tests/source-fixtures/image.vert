#version 450
layout(location = 0) out vec2 texture_coordinate;

void main() {
    texture_coordinate = vec2(0.0, 1.0);
    gl_Position = vec4(texture_coordinate, 0.0, 1.0);
}
