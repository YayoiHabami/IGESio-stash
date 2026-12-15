// Tessellation Evaluation Shader for Rational B-Spline Surface (type 128)
//
// THIS CODE REQUIRES THE FOLLOWING VARIABLES TO BE BOUND:
// - EntityDependent (uniform):
//   - degreeU, degreeV (uniform int)
//   - numCtrlPointsU, numCtrlPointsV (uniform int)
//   - paramRangeU, paramRangeV (uniform vec2)
// - EntityDependent (buffer texture):
//   - knotsU (uniform samplerBuffer; R32F) - r = knot value
//   - knotsV (uniform samplerBuffer; R32F) - r = knot value
//   - controlPointsWithWeights (uniform samplerBuffer; RGBA32F)
//     - xyz = control point, w = weight
// - General:
//   - model (uniform mat4)
//   - view (uniform mat4)
//   - projection (uniform mat4)
#version 410 core
layout (quads, equal_spacing, ccw) in;

// constants
const int MAX_DEGREE = 5;

// NURBS surface definition
uniform int degreeU, degreeV;
uniform int numCtrlPointsU, numCtrlPointsV;
uniform vec2 paramRangeU;
uniform vec2 paramRangeV;

// Use buffer textures for large data arrays
uniform samplerBuffer knotsU;
uniform samplerBuffer knotsV;
uniform samplerBuffer controlPointsWithWeights; // vec4(x, y, z, weight)

// transformation
uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

// Data to pass to Fragment Shader
out vec3 fragPos_WorldSpace;
out vec3 fragNormal_WorldSpace;
out vec2 fragTexCoord;

// Accessors required by nurbs_surface_prop.glsl
float getKnotU(int i) {
    return texelFetch(knotsU, i).r;
}
float getKnotV(int i) {
    return texelFetch(knotsV, i).r;
}
vec4 getControlPoint(int i) {
    return texelFetch(controlPointsWithWeights, i);
}

#include "glsl/common/nurbs_surface_prop.glsl"



void main() {
    // Map gl_TessCoord (range [0, 1]) to the surface's parameter range
    float u = paramRangeU.x + gl_TessCoord.x * (paramRangeU.y - paramRangeU.x);
    float v = paramRangeV.x + gl_TessCoord.y * (paramRangeV.y - paramRangeV.x);
    // Pass normalized (u, v) for texture mapping
    fragTexCoord = vec2((u - paramRangeU.x) / (paramRangeU.y - paramRangeU.x),
                        (v - paramRangeV.x) / (paramRangeV.y - paramRangeV.x));

    // Calculate the position and normal in object space
    vec3 pos_ObjectSpace, normal_ObjectSpace;
    computeNURBSSurfaceProperties(u, v, pos_ObjectSpace, normal_ObjectSpace);

    // Transform position and normal to world space for lighting calculations
    fragPos_WorldSpace = vec3(model * vec4(pos_ObjectSpace, 1.0));
    // Use the inverse transpose of the model matrix for the normal
    // This correctly handles non-uniform scaling
    fragNormal_WorldSpace = mat3(transpose(inverse(model))) * normal_ObjectSpace;

    // Final vertex position for rasterization
    gl_Position = projection * view * vec4(fragPos_WorldSpace, 1.0);
}