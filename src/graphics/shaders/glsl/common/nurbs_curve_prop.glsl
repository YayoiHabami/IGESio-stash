// Common GLSL Code for NURBS Curve Properties Computation
// This section implements the evaluation of a NURBS curve at given
// (u, v) parameters, including the computation of the curve point
// (`computeNURBSCurvePoint`).
//
// THIS SECTION NEEDS THE FOLLOWING VARIABLES AND FUNCTIONS DEFINED:
// - degreeT (int)
// - numCtrlPointsT (int)
// - paramRangeT (vec2)
// - getKnotT(int) -> float (i-th knot value)
// - getControlPointT(int) -> vec4 (x,y,z = i-th control point, w = weight)
// - MAX_DEGREE (const int)
//
// The data source of the knots and control points (buffer texture, etc.)
// is left to the including shader; this section only calls the accessors.
//
// This section provides the following struct:
// - BasisFunctionResult
//
// This section provides the following functions:
// - computeBasisFunctions(float) -> BasisFunctionResult
// - computeNURBSCurvePoint(float) -> vec3



// Index into a flattened (MAX_DEGREE + 1) x (MAX_DEGREE + 1) table.
// GLSL 4.10 does not support arrays of arrays, so 2D tables are stored
// as 1D arrays and indexed through this macro.
#define NURBS_TABLE_INDEX(i, j) ((i) * (MAX_DEGREE + 1) + (j))

// Struct to hold the results of basis function calculation
struct BasisFunctionResult {
    int knotSpan;
    float N[MAX_DEGREE + 1];     // Basis function values
};

// Computes B-spline basis functions. Based on "The NURBS Book" Algorithm A2.3.
//
// Parameters:
// - t: Parameter value
// Returns:
// - BasisFunctionResult struct containing knot span, basis function values
BasisFunctionResult computeBasisFunctions(float t) {
    BasisFunctionResult result;

    // Finds the knot span index
    t = clamp(t, paramRangeT.x, paramRangeT.y);
    if (t >= getKnotT(numCtrlPointsT)) {
        // Special cases at the boundaries
        result.knotSpan = numCtrlPointsT - 1;
    } else {
        // Binary search (similar to 'std::upper_bound')
        int low = degreeT;
        int high = numCtrlPointsT;
        while (low < high) {
            int mid = low + (high - low) / 2;
            if (t < getKnotT(mid)) {
                high = mid;
            } else {
                low = mid + 1;
            }
        }
        result.knotSpan = low - 1;
    }

    // Compute basis functions
    float left[MAX_DEGREE + 1];
    float right[MAX_DEGREE + 1];
    // ndu[NURBS_TABLE_INDEX(i, j)] is the (i, j) element of the table
    float ndu[(MAX_DEGREE + 1) * (MAX_DEGREE + 1)];
    ndu[NURBS_TABLE_INDEX(0, 0)] = 1.0;
    for (int j = 1; j <= degreeT; ++j) {
        left[j] = t - getKnotT(result.knotSpan + 1 - j);
        right[j] = getKnotT(result.knotSpan + j) - t;
        float saved = 0.0;
        for (int r = 0; r < j; ++r) {
            ndu[NURBS_TABLE_INDEX(j, r)] = right[r + 1] + left[j - r];
            float temp = ndu[NURBS_TABLE_INDEX(r, j - 1)]
                       / ndu[NURBS_TABLE_INDEX(j, r)];
            ndu[NURBS_TABLE_INDEX(r, j)] = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        ndu[NURBS_TABLE_INDEX(j, j)] = saved;
    }
    for (int j = 0; j <= degreeT; ++j) {
        result.N[j] = ndu[NURBS_TABLE_INDEX(j, degreeT)];
    }

    return result;
}


/// Calculate the NURBS curve point at parameter t
//
// Parameters:
// - t: Parameter value
//
// Returns:
// - C(t)
vec3 computeNURBSCurvePoint(float t) {
    // Compute basis functions
    BasisFunctionResult basisResult = computeBasisFunctions(t);

    // Calculate the point coordinates according to the NURBS definition
    vec3 numerator = vec3(0.0);
    float denominator = 0.0;

    for (int i = 0; i <= degreeT; ++i) {
        int cp_idx = basisResult.knotSpan - degreeT + i;
        if (cp_idx < 0 || cp_idx >= numCtrlPointsT) continue;

        vec4 controlPoint = getControlPointT(cp_idx);
        float temp = basisResult.N[i] * controlPoint.w;
        numerator += controlPoint.xyz * temp;
        denominator += temp;
    }

    // Avoid division by zero
    if (abs(denominator) < 1e-6) {
        return getControlPointT(basisResult.knotSpan - degreeT).xyz;
    }

    return numerator / denominator;
}
