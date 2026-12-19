// Where each varying sits. Forward+ gives every one a fixed place, 15 in all, so a card with 16 has one left for the
// material. One mode's lean core gives places only to those that are there.
#ifdef ONE_LEAN

#ifdef NORMAL_USED
#define ONE_N 1
#else
#define ONE_N 0
#endif
#ifdef COLOR_USED
#define ONE_C 1
#else
#define ONE_C 0
#endif
#ifdef UV_USED
#define ONE_U 1
#else
#define ONE_U 0
#endif
#if defined(UV2_USED) || defined(USE_LIGHTMAP)
#define ONE_U2 1
#else
#define ONE_U2 0
#endif
#ifdef TANGENT_USED
#define ONE_T 2
#else
#define ONE_T 0
#endif
#ifdef MOTION_VECTORS
#define ONE_M 2
#else
#define ONE_M 0
#endif
#ifdef MODE_DUAL_PARABOLOID
#define ONE_D 1
#else
#define ONE_D 0
#endif
#ifdef USE_MULTIVIEW
#define ONE_V 1
#else
#define ONE_V 0
#endif
#if !defined(MODE_RENDER_DEPTH) && !defined(MODE_UNSHADED) && defined(USE_VERTEX_LIGHTING)
#define ONE_L 2
#else
#define ONE_L 0
#endif
#if defined(POINT_SIZE_USED) && defined(POINT_COORD_USED)
#define ONE_P 1
#else
#define ONE_P 0
#endif

#define ONE_LOC_VERTEX 0
#define ONE_LOC_INSTANCE 1
#define ONE_LOC_NORMAL 2
#define ONE_LOC_COLOR (2 + ONE_N)
#define ONE_LOC_UV (2 + ONE_N + ONE_C)
#define ONE_LOC_UV2 (2 + ONE_N + ONE_C + ONE_U)
#define ONE_LOC_TANGENT (2 + ONE_N + ONE_C + ONE_U + ONE_U2)
#define ONE_LOC_BINORMAL (3 + ONE_N + ONE_C + ONE_U + ONE_U2)
#define ONE_LOC_SCREEN (2 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T)
#define ONE_LOC_PREV_SCREEN (3 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T)
#define ONE_LOC_DP (2 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T + ONE_M)
#define ONE_LOC_COMBINED (2 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T + ONE_M + ONE_D)
#define ONE_LOC_VDIFF (2 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T + ONE_M + ONE_D + ONE_V)
#define ONE_LOC_VSPEC (3 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T + ONE_M + ONE_D + ONE_V)
#define ONE_LOC_POINT (2 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T + ONE_M + ONE_D + ONE_V + ONE_L)
#define ONE_VARYING_BASE (2 + ONE_N + ONE_C + ONE_U + ONE_U2 + ONE_T + ONE_M + ONE_D + ONE_V + ONE_L + ONE_P)

#else

#define ONE_LOC_VERTEX 0
#define ONE_LOC_NORMAL 1
#define ONE_LOC_COLOR 2
#define ONE_LOC_UV 3
#define ONE_LOC_UV2 4
#define ONE_LOC_TANGENT 5
#define ONE_LOC_BINORMAL 6
#define ONE_LOC_SCREEN 7
#define ONE_LOC_PREV_SCREEN 8
#define ONE_LOC_DP 9
#define ONE_LOC_INSTANCE 10
#define ONE_LOC_COMBINED 11
#define ONE_LOC_VDIFF 12
#define ONE_LOC_VSPEC 13
#define ONE_LOC_POINT 14

#endif // ONE_LEAN
