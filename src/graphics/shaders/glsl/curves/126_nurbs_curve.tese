// Tessellation Evaluation Shader for Rational B-Spline Curve (type 126)
//
// THIS CODE REQUIRES THE FOLLOWING VARIABLES TO BE BOUND:
// - EntityDependent (uniform):
//   - degreeT (uniform int)
//   - numCtrlPointsT (uniform int)
//   - paramRangeT (uniform vec2)
// - EntityDependent (buffer texture)
//   - knotsT (uniform samplerBuffer; R32F) - r = knot value
//   - controlPointsWithWeightsT (uniform samplerBuffer; RGBA32F)
//     - xyz = control point, w = weight
// - General:
//   - model (uniform mat4)
//   - view (uniform mat4)
//   - projection (uniform mat4)
#version 410 core
layout (isolines, equal_spacing, ccw) in;

// constants
const int MAX_DEGREE = 5;

// parameters
uniform int degreeT;
uniform int numCtrlPointsT;
uniform vec2 paramRangeT;  // [start, end]

// Use buffer textures for large data arrays
uniform samplerBuffer knotsT;
uniform samplerBuffer controlPointsWithWeightsT; // vec4(x, y, z, weight)

// transformation
uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

// Accessors required by nurbs_curve_prop.glsl
float getKnotT(int i) {
    return texelFetch(knotsT, i).r;
}
vec4 getControlPointT(int i) {
    return texelFetch(controlPointsWithWeightsT, i);
}

#include "glsl/common/nurbs_curve_prop.glsl"

void main() {
    // Map gl_TessCoord.x (range [0, 1]) to the curve's parameter range [start, end]
    float t = paramRangeT.x + gl_TessCoord.x * (paramRangeT.y - paramRangeT.x);

    // Calculate the coordinates on the curve
    vec3 pos = computeNURBSCurvePoint(t);

    // Perform coordinate transformation and set the final vertex position
    gl_Position = projection * view * model * vec4(pos, 1.0);
}
