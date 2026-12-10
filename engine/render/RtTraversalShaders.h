#pragma once
namespace aiverse::render::rtrefl {
#if defined(__EMSCRIPTEN__)
inline constexpr char kRtTraversalGlsl[] = "";
#else
inline constexpr char kRtTraversalGlsl[]=R"RT(struct RtrHit { bool hit; float t; uint custom; uint prim; vec2 bc; bool front; };

// Nearest hit. Non-opaque candidates (alpha-tested instances, mask bit2) are accepted only when
// their material passes the alpha test at the candidate point.
RtrHit rtrTrace(vec3 o, vec3 d, float tMax, uint cullMask, bool anyHit) {
    rayQueryEXT q;
    uint flags = anyHit ? gl_RayFlagsTerminateOnFirstHitEXT : gl_RayFlagsNoneEXT;
    rayQueryInitializeEXT(q, scene, flags, cullMask, o, 0.0, d, tMax);
    while (rayQueryProceedEXT(q)) {
        if (rayQueryGetIntersectionTypeEXT(q, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            uint c = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false));
            uint prim = uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false));
            bool accept = rtrRecordOk(c, prim);
            if (accept) {
                RtInstance inst = rtInstances[c];
                RtMaterial m = rtMaterials[inst.materialIndex];
                vec2 bc = rayQueryGetIntersectionBarycentricsEXT(q, false);
                accept = rtAlphaTest(m, inst, rtrUv(inst, prim, bc), 0.0);
            }
            if (accept) rayQueryConfirmIntersectionEXT(q);
        }
    }
    RtrHit h;
    h.hit = rayQueryGetIntersectionTypeEXT(q, true) != gl_RayQueryCommittedIntersectionNoneEXT;
    h.t = h.hit ? rayQueryGetIntersectionTEXT(q, true) : 0.0;
    h.custom = h.hit ? uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, true)) : 0u;
    h.prim = h.hit ? uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, true)) : 0u;
    h.bc = h.hit ? rayQueryGetIntersectionBarycentricsEXT(q, true) : vec2(0.0);
    if (h.hit && !rtrRecordOk(h.custom, h.prim)) h.hit = false;   // opaque instance without a record: not traced
    h.front = h.hit && !anyHit ? rtrFrontFace(rtInstances[h.custom], h.prim, d) : true;   // shadow rays need no facing
    return h;
})RT";
#endif
#if defined(__EMSCRIPTEN__)
inline constexpr char kRtTraversalMsl[] = "";
#else
inline constexpr char kRtTraversalMsl[]=R"RT(struct RtrHit { bool hit; float t; uint custom; uint prim; float2 bc; bool front; };
static RtrHit rtrTrace(RTR_TRACE, float3 o, float3 d, float tMax, uint mask, bool anyHit) {
    ray r(o, d, 0.0f, tMax);
    intersection_params params;
    params.assume_geometry_type(geometry_type::triangle);
    params.accept_any_intersection(anyHit);
    intersection_query<triangle_data, instancing> q;
    q.reset(r, tlas, mask, params);
    while (q.next()) {
        if (q.get_candidate_intersection_type() == intersection_type::triangle) {
            uint row = q.get_candidate_user_instance_id();
            bool accept = rtrRecordOk(rtrBounds, instances, row, q.get_candidate_primitive_id());
            if (accept) {
                RtInstance inst = instances[row];
                RtMaterial m = materials[inst.materialIndex];
                float2 bc = q.get_candidate_triangle_barycentric_coord();
                accept = rtAlphaTest(table, smp, m, inst, rtrUv(rtrRef(instances, row), q.get_candidate_primitive_id(), bc), 0.0f);
            }
            if (accept) q.commit_triangle_intersection();
        }
    }
    RtrHit h;
    h.hit = q.get_committed_intersection_type() == intersection_type::triangle;
    h.t = h.hit ? q.get_committed_distance() : 0.0f;
    h.custom = h.hit ? q.get_committed_user_instance_id() : 0u;
    h.prim = h.hit ? q.get_committed_primitive_id() : 0u;
    h.bc = h.hit ? q.get_committed_triangle_barycentric_coord() : float2(0.0f);
    if (h.hit && !rtrRecordOk(rtrBounds, instances, h.custom, h.prim)) h.hit = false;   // opaque instance without a record
    h.front = h.hit && !anyHit ? rtrFrontFace(rtrRef(instances, h.custom), h.prim, d) : true;   // shadow rays need no facing
    return h;
})RT";
#endif
}
