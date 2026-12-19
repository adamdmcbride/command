// Box3D (../../box3d) as the few calls physics needs: plain numbers in and out. Worlds, bodies and joints are the numbers
// b3Store...Id makes; a body is told of by its place in Box3D's list (the number's top half, less 1).
#include "box3d/box3d.h"
#include "box3d/collision.h"

#include "body.h"
#include "contact.h"
#include "core.h"
#include "physics_world.h"
#include "recording.h"
#include "replay.h"
#include "shape.h"
#include "world_snapshot.h"

#include <string.h>

enum { SPHERE, BOX, CAPSULE, LAND, HULL, MESH };

static b3BodyId body_of(uint64_t body) { return b3LoadBodyId(body); }
static uint32_t place_of(b3ShapeId shape) { return (uint32_t)(b3Shape_GetBody(shape).index1 - 1); }
static b3ShapeId shape_of(uint64_t body) {
	b3ShapeId shape = b3_nullShapeId;
	b3Body_GetShapes(body_of(body), &shape, 1);
	return shape;
}
static float nearest_float(float x) { return x < 1e-9f ? 1e-9f : x; }

uint32_t pb_new(uint32_t workers, b3EnqueueTaskCallback *enqueue, b3FinishTaskCallback *finish) {
	b3WorldDef def = b3DefaultWorldDef();
	def.workerCount = workers;
	def.enqueueTask = enqueue;
	def.finishTask = finish;
	def.restitutionThreshold = 0.5f;
	def.maximumLinearSpeed = 2000.0f;
	return b3StoreWorldId(b3CreateWorld(&def));
}
void pb_free(uint32_t world) { b3DestroyWorld(b3LoadWorldId(world)); }
void pb_gravity(uint32_t world, const b3Vec3 *gravity) { b3World_SetGravity(b3LoadWorldId(world), *gravity); }
void pb_workers(uint32_t world, uint32_t count) { b3World_SetWorkerCount(b3LoadWorldId(world), (int)count); }
void pb_step(uint32_t world, float seconds, uint32_t substeps) { b3World_Step(b3LoadWorldId(world), seconds, (int)substeps); }

typedef struct Made {
	uint32_t shape; // as the list above
	b3Vec3 size; // half sizes; a radius, and half the straight length; or a land's cell
	float mass, friction, bounce;
	uint32_t kind, meets, ghost, upright;
	const b3Vec3 *points; // a hull's or a mesh's
	const float *heights;
	const int32_t *corners;
	uint32_t count, triangles, wide, deep;
} Made;

// A shape on a body. What it needs kept as long as it lives comes back in `keep`.
static bool add_shape(b3BodyId body, const b3ShapeDef *def, const Made *made, void **keep) {
	b3ShapeDef with = *def;
	const float heavy = made->mass;
	switch (made->shape) {
		case SPHERE: {
			const b3Sphere ball = { b3Vec3_zero, made->size.x };
			with.density = heavy / nearest_float(b3ComputeSphereMass(&ball, 1.0f).mass);
			b3CreateSphereShape(body, &with, &ball);
			return true;
		}
		case CAPSULE: {
			const b3Capsule pill = { { 0, -made->size.y, 0 }, { 0, made->size.y, 0 }, made->size.x };
			with.density = heavy / nearest_float(b3ComputeCapsuleMass(&pill, 1.0f).mass);
			b3CreateCapsuleShape(body, &with, &pill);
			return true;
		}
		case BOX: {
			const b3BoxHull box = b3MakeBoxHull(made->size.x, made->size.y, made->size.z);
			with.density = heavy / nearest_float(b3ComputeHullMass(&box.base, 1.0f).mass);
			b3CreateHullShape(body, &with, &box.base);
			return true;
		}
		case HULL: {
			b3HullData *hull = b3CreateHull(made->points, (int)made->count, 44);
			if (hull == NULL) {
				return false;
			}
			with.density = heavy / nearest_float(b3ComputeHullMass(hull, 1.0f).mass);
			b3CreateHullShape(body, &with, hull);
			b3DestroyHull(hull);
			return true;
		}
		case LAND: {
			b3HeightFieldDef grid = { 0 };
			grid.heights = (float *)made->heights;
			grid.scale = made->size;
			grid.countX = (int)made->wide;
			grid.countZ = (int)made->deep;
			float low = FLT_MAX, high = -FLT_MAX;
			const size_t cells = (size_t)(made->wide - 1) * (made->deep - 1);
			for (size_t i = 0; i < (size_t)made->wide * made->deep; i++) {
				low = made->heights[i] < low ? made->heights[i] : low;
				high = made->heights[i] > high ? made->heights[i] : high;
			}
			grid.globalMinimumHeight = low;
			grid.globalMaximumHeight = high > low + 0.01f ? high : low + 0.01f;
			grid.materialIndices = b3Alloc(cells);
			memset(grid.materialIndices, 0, cells);
			b3HeightFieldData *field = b3CreateHeightField(&grid);
			b3Free(grid.materialIndices, cells);
			if (field == NULL) {
				return false;
			}
			b3CreateHeightFieldShape(body, &with, field);
			*keep = field;
			return true;
		}
		case MESH: {
			b3MeshDef soup = { 0 };
			soup.vertices = (b3Vec3 *)made->points;
			soup.indices = (int32_t *)made->corners;
			soup.vertexCount = (int)made->count;
			soup.triangleCount = (int)made->triangles;
			soup.weldVertices = true;
			soup.weldTolerance = 1e-4f;
			soup.identifyEdges = true;
			b3MeshData *mesh = b3CreateMesh(&soup, NULL, 0);
			if (mesh == NULL) {
				return false;
			}
			b3CreateMeshShape(body, &with, mesh, (b3Vec3){ 1, 1, 1 });
			*keep = mesh;
			return true;
		}
		default: return false;
	}
}
void pb_unkeep(uint32_t shape, void *kept) {
	if (kept != NULL && shape == LAND) {
		b3DestroyHeightField(kept);
	} else if (kept != NULL && shape == MESH) {
		b3DestroyMesh(kept);
	}
}

static b3ShapeDef shape_def(float friction, float bounce, uint32_t kind, uint32_t meets, bool ghost) {
	b3ShapeDef def = b3DefaultShapeDef();
	def.baseMaterial.friction = friction;
	def.baseMaterial.restitution = bounce;
	def.filter.categoryBits = kind;
	def.filter.maskBits = meets;
	def.isSensor = ghost; // told of by pb_met, for Box3D's own sensors miss ground, meshes and each other
	def.enableContactEvents = true;
	def.invokeContactCreation = true; // one that never moves meets what is there already
	return def;
}

// 0 for a shape that cannot be.
uint64_t pb_add(uint32_t world, const Made *made, const b3Vec3 *at, const b3Quat *turn, void **keep) {
	b3BodyDef def = b3DefaultBodyDef();
	def.type = made->mass > 0.0f ? b3_dynamicBody : b3_staticBody;
	def.position = *at;
	def.rotation = *turn;
	def.fixedRotation = made->upright;
	def.enableContactRecycling = !made->upright;
	const b3BodyId body = b3CreateBody(b3LoadWorldId(world), &def);
	const b3ShapeDef shape = shape_def(made->friction, made->bounce, made->kind, made->meets, made->ghost);
	*keep = NULL;
	if (!add_shape(body, &shape, made, keep)) {
		b3DestroyBody(body);
		return 0;
	}
	return b3StoreBodyId(body);
}

// A box about its own middle and turned its own way, for points too flat for a hull.
uint64_t pb_add_flat(uint32_t world, const Made *made, const b3Vec3 *at, const b3Quat *turn, const b3Vec3 *middle, const b3Matrix3 *axes) {
	b3BodyDef def = b3DefaultBodyDef();
	def.type = made->mass > 0.0f ? b3_dynamicBody : b3_staticBody;
	def.position = *at;
	def.rotation = *turn;
	const b3BodyId body = b3CreateBody(b3LoadWorldId(world), &def);
	b3ShapeDef shape = shape_def(made->friction, made->bounce, made->kind, made->meets, made->ghost);
	const b3Transform place = { *middle, b3NormalizeQuat(b3MakeQuatFromMatrix(axes)) };
	const b3BoxHull box = b3MakeTransformedBoxHull(made->size.x, made->size.y, made->size.z, place);
	shape.density = made->mass / nearest_float(b3ComputeHullMass(&box.base, 1.0f).mass);
	b3CreateHullShape(body, &shape, &box.base);
	return b3StoreBodyId(body);
}

// Wakes what touches it, as well.
void pb_wake(uint64_t body) {
	const b3BodyId id = body_of(body);
	b3World *world = b3GetWorld(id.world0);
	b3Body *of = b3GetBodyFullId(world, id);
	if (of->type != b3_staticBody) {
		b3Body_SetAwake(id, true);
	}
	// waking one changes no list of touches
	for (int key = of->headContactKey; key != B3_NULL_INDEX;) {
		b3Contact *contact = b3Array_Get(world->contacts, key >> 1);
		const b3Body *other = b3Array_Get(world->bodies, contact->edges[(key & 1) ^ 1].bodyId);
		key = contact->edges[key & 1].nextKey;
		if (other->type == b3_dynamicBody && other->setIndex >= b3_firstSleepingSet) {
			b3Body_SetAwake((b3BodyId){ other->id + 1, id.world0, other->generation }, true);
		}
	}
}
void pb_remove(uint64_t body) { b3DestroyBody(body_of(body)); }
void pb_place(uint64_t body, const b3Vec3 *at, const b3Quat *turn) { b3Body_SetTransform(body_of(body), *at, *turn); }
void pb_moves(uint64_t body) { b3Body_SetType(body_of(body), b3_kinematicBody); }
void pb_motion(uint64_t body, const b3Vec3 *velocity, const b3Vec3 *spin) {
	b3Body_SetLinearVelocity(body_of(body), *velocity);
	b3Body_SetAngularVelocity(body_of(body), *spin);
}
void pb_push(uint64_t body, const b3Vec3 *push, const b3Vec3 *at) { b3Body_ApplyLinearImpulse(body_of(body), *push, *at, true); }
// Until the next step, which wakes nothing.
void pb_force(uint64_t body, const b3Vec3 *force, const b3Vec3 *twist) {
	b3Body_ApplyForceToCenter(body_of(body), *force, false);
	b3Body_ApplyTorque(body_of(body), *twist, false);
}
void pb_bounds(uint64_t body, b3Vec3 *low, b3Vec3 *high) {
	const b3AABB box = b3Body_ComputeAABB(body_of(body));
	*low = box.lowerBound;
	*high = box.upperBound;
}
// A hull's middle, its lowest and highest corner, and its volume.
void pb_hull(uint64_t body, float *out) {
	const b3HullData *hull = b3Shape_GetHull(shape_of(body));
	const b3Vec3 parts[3] = { hull->center, hull->aabb.lowerBound, hull->aabb.upperBound };
	memcpy(out, parts, sizeof(parts));
	out[9] = hull->volume;
}
// The lowest and highest of a body on the line down from a place.
bool pb_over(uint64_t body, const b3Vec3 *from, float far, float *low, float *high) {
	const b3ShapeId shape = shape_of(body);
	const b3WorldCastOutput down = b3Shape_RayCast(shape, *from, (b3Vec3){ 0, -far, 0 });
	if (!down.hit) {
		return false;
	}
	const b3WorldCastOutput up = b3Shape_RayCast(shape, (b3Vec3){ from->x, from->y - far, from->z }, (b3Vec3){ 0, far, 0 });
	*high = down.point.y;
	*low = up.hit ? up.point.y : down.point.y;
	return true;
}
void pb_fast(uint64_t body, bool fast) { b3Body_SetBullet(body_of(body), fast); }
void pb_read_motion(uint64_t body, b3Vec3 *velocity, b3Vec3 *spin) {
	*velocity = b3Body_GetLinearVelocity(body_of(body));
	*spin = b3Body_GetAngularVelocity(body_of(body));
}
bool pb_awake(uint64_t body) { return b3Body_IsAwake(body_of(body)); }
void pb_surface(uint64_t body, float friction, float bounce) {
	const b3ShapeId shape = shape_of(body);
	b3Shape_SetFriction(shape, friction);
	b3Shape_SetRestitution(shape, bounce);
	// a touch kept from the last step would keep its old friction
	const b3BodyId id = body_of(body);
	b3World *world = b3GetWorld(id.world0);
	for (int key = b3GetBodyFullId(world, id)->headContactKey; key != B3_NULL_INDEX;) {
		b3Contact *contact = b3Array_Get(world->contacts, key >> 1);
		contact->flags &= ~b3_relativeTransformValid;
		key = contact->edges[key & 1].nextKey;
	}
}
void pb_meets(uint64_t body, uint32_t kind, uint32_t meets, bool ghost) {
	const b3ShapeId shape = shape_of(body);
	if (b3Shape_IsSensor(shape) == ghost) {
		b3Filter filter = b3Shape_GetFilter(shape);
		filter.categoryBits = kind;
		filter.maskBits = meets;
		b3Shape_SetFilter(shape, filter, true);
		return;
	}
	// what it is cannot be changed: the same shape again
	const b3BodyId id = body_of(body);
	b3ShapeDef def = shape_def(b3Shape_GetFriction(shape), b3Shape_GetRestitution(shape), kind, meets, ghost);
	def.density = b3Shape_GetDensity(shape);
	def.updateBodyMass = false;
	switch (b3Shape_GetType(shape)) {
		case b3_sphereShape: {
			const b3Sphere ball = b3Shape_GetSphere(shape);
			b3CreateSphereShape(id, &def, &ball);
		} break;
		case b3_capsuleShape: {
			const b3Capsule pill = b3Shape_GetCapsule(shape);
			b3CreateCapsuleShape(id, &def, &pill);
		} break;
		case b3_hullShape: b3CreateHullShape(id, &def, b3Shape_GetHull(shape)); break;
		case b3_meshShape: b3CreateMeshShape(id, &def, b3Shape_GetMesh(shape).data, b3Shape_GetMesh(shape).scale); break;
		case b3_heightShape: b3CreateHeightFieldShape(id, &def, b3Shape_GetHeightField(shape)); break;
		default: return;
	}
	const b3MassData mass = b3Body_GetMassData(id);
	b3DestroyShape(shape, false);
	if (b3Body_GetType(id) == b3_dynamicBody) {
		b3Body_SetMassData(id, mass);
	}
}

static b3QueryFilter all(void) {
	b3QueryFilter filter = b3DefaultQueryFilter();
	filter.categoryBits = filter.maskBits = UINT64_MAX;
	return filter;
}
static bool wake(b3ShapeId shape, void *context) {
	(void)context;
	const b3BodyId body = b3Shape_GetBody(shape);
	if (b3Body_GetType(body) == b3_dynamicBody) {
		b3Body_SetAwake(body, true);
	}
	return true;
}
// Another mesh for a mesh's body, and wakes what is by the old one or the new. False, with nothing changed, if it is none.
bool pb_set_mesh(uint32_t world, uint64_t body, const Made *made, void **keep) {
	const b3ShapeId old = shape_of(body);
	const b3Filter filter = b3Shape_GetFilter(old);
	const b3ShapeDef def = shape_def(b3Shape_GetFriction(old), b3Shape_GetRestitution(old), (uint32_t)filter.categoryBits, (uint32_t)filter.maskBits, b3Shape_IsSensor(old));
	b3AABB reach = b3Shape_GetAABB(old);
	if (!add_shape(body_of(body), &def, made, keep)) {
		return false;
	}
	reach = b3AABB_Union(reach, b3Shape_GetAABB(shape_of(body))); // the newest is first
	const b3Vec3 near = { 0.1f, 0.1f, 0.1f };
	reach.lowerBound = b3Sub(reach.lowerBound, near);
	reach.upperBound = b3Add(reach.upperBound, near);
	b3World_OverlapAABB(b3LoadWorldId(world), reach, all(), wake, NULL);
	b3DestroyShape(old, false);
	return true;
}

typedef struct Moved {
	uint32_t body, asleep;
	b3Vec3 at;
	b3Quat turn;
	b3Vec3 velocity, spin;
} Moved;

// What moved in the last step. Returns how many there are.
size_t pb_moved(uint32_t world, Moved *out, size_t most) {
	const b3BodyEvents events = b3World_GetBodyEvents(b3LoadWorldId(world));
	for (int i = 0; i < events.moveCount && (size_t)i < most; i++) {
		const b3BodyMoveEvent *e = events.moveEvents + i;
		out[i] = (Moved){ (uint32_t)(e->bodyId.index1 - 1), e->fellAsleep, e->transform.p, e->transform.q,
			b3Body_GetLinearVelocity(e->bodyId), b3Body_GetAngularVelocity(e->bodyId) };
	}
	return (size_t)events.moveCount;
}
// The pairs that began to touch in the last step.
size_t pb_began(uint32_t world, uint32_t *pairs, size_t most) {
	const b3ContactEvents events = b3World_GetContactEvents(b3LoadWorldId(world));
	for (int i = 0; i < events.beginCount && (size_t)i < most; i++) {
		pairs[i * 2] = place_of(events.beginEvents[i].shapeIdA);
		pairs[i * 2 + 1] = place_of(events.beginEvents[i].shapeIdB);
	}
	return (size_t)events.beginCount;
}

// The points of a round-cornered shape, turned; its place is left out.
static b3ShapeProxy outline(const b3Vec3 *points, int count, float radius, b3Quat turn, b3Vec3 *room) {
	for (int i = 0; i < count; i++) {
		room[i] = b3RotateVector(turn, points[i]);
	}
	return (b3ShapeProxy){ room, count, radius };
}
// None (count 0) for ground and meshes.
static b3ShapeProxy outline_of(b3ShapeId shape, b3Quat turn, b3Vec3 *room) {
	switch (b3Shape_GetType(shape)) {
		case b3_sphereShape: {
			const b3Sphere ball = b3Shape_GetSphere(shape);
			return outline(&ball.center, 1, ball.radius, turn, room);
		}
		case b3_capsuleShape: {
			const b3Capsule pill = b3Shape_GetCapsule(shape);
			return outline(&pill.center1, 2, pill.radius, turn, room);
		}
		case b3_hullShape: {
			const b3HullData *hull = b3Shape_GetHull(shape);
			return outline(b3GetHullPoints(hull), hull->vertexCount, 0.0f, turn, room);
		}
		default: return (b3ShapeProxy){ room, 0, 0.0f };
	}
}
typedef struct Met {
	b3BodyId ghost;
	uint32_t *out;
	size_t most, count;
	bool check;
} Met;
static bool met(b3ShapeId shape, void *context) {
	Met *list = context;
	const b3BodyId body = b3Shape_GetBody(shape);
	if (B3_ID_EQUALS(body, list->ghost)) {
		return true;
	}
	if (list->check) {
		// the ghost is ground or a mesh: is the other in it?
		b3Vec3 room[B3_MAX_SHAPE_CAST_POINTS];
		const b3WorldTransform at = b3Body_GetTransform(body);
		const b3ShapeProxy proxy = outline_of(shape, at.q, room);
		if (proxy.count == 0 || !b3Body_OverlapShape(list->ghost, at.p, &proxy, all(), b3Body_GetTransform(list->ghost))) {
			return true;
		}
	}
	if (list->count < list->most) {
		list->out[list->count] = (uint32_t)(body.index1 - 1);
	}
	list->count++;
	return true;
}
// Everything a ghost is in, or that is in it. Returns how many there are.
size_t pb_met(uint32_t world, uint64_t ghost, uint32_t *out, size_t most) {
	const b3ShapeId shape = shape_of(ghost);
	const b3Filter mine = b3Shape_GetFilter(shape);
	b3QueryFilter filter = b3DefaultQueryFilter();
	filter.categoryBits = mine.categoryBits;
	filter.maskBits = mine.maskBits;
	b3Vec3 room[B3_MAX_SHAPE_CAST_POINTS];
	const b3WorldTransform at = b3Body_GetTransform(body_of(ghost));
	const b3ShapeProxy proxy = outline_of(shape, at.q, room);
	Met list = { body_of(ghost), out, most, 0, proxy.count == 0 };
	if (proxy.count > 0) {
		b3World_OverlapShape(b3LoadWorldId(world), at.p, &proxy, filter, met, &list);
	} else {
		b3World_OverlapAABB(b3LoadWorldId(world), b3Shape_GetAABB(shape), filter, met, &list);
	}
	return list.count;
}

static size_t put(b3Vec3 *out, size_t most, size_t count, const b3Vec3 *points, const int corners[3], b3WorldTransform at) {
	for (int i = 0; i < 3 && count + i < most; i++) {
		out[count + i] = b3TransformWorldPoint(at, points[corners[i]]);
	}
	return count + 3;
}
// The triangles of a hull's or a mesh's surface, three corners each, in the world. Returns how many corners there are.
size_t pb_faces(uint64_t body, b3Vec3 *out, size_t most) {
	const b3ShapeId shape = shape_of(body);
	const b3WorldTransform at = b3Body_GetTransform(body_of(body));
	size_t count = 0;
	if (b3Shape_GetType(shape) == b3_meshShape) {
		const b3MeshData *mesh = b3Shape_GetMesh(shape).data;
		const b3MeshTriangle *triangles = b3GetMeshTriangles(mesh);
		for (int i = 0; i < mesh->triangleCount; i++) {
			count = put(out, most, count, b3GetMeshVertices(mesh), (int[3]){ triangles[i].index1, triangles[i].index2, triangles[i].index3 }, at);
		}
	} else if (b3Shape_GetType(shape) == b3_hullShape) {
		const b3HullData *hull = b3Shape_GetHull(shape);
		const b3HullHalfEdge *edges = b3GetHullEdges(hull);
		for (int i = 0; i < hull->faceCount; i++) {
			const int first = b3GetHullFaces(hull)[i].edge;
			for (int e = edges[first].next; edges[e].next != first; e = edges[e].next) {
				count = put(out, most, count, b3GetHullPoints(hull), (int[3]){ edges[first].origin, edges[e].origin, edges[edges[e].next].origin }, at);
			}
		}
	}
	return count;
}

// What a body stands on: the direction up from it, and the other body.
bool pb_floor(uint64_t body, float least, b3Vec3 *up, uint32_t *on) {
	const b3BodyId id = body_of(body);
	b3World *world = b3GetWorld(id.world0);
	bool found = false;
	for (int key = b3GetBodyFullId(world, id)->headContactKey; key != B3_NULL_INDEX;) {
		const b3Contact *contact = b3Array_Get(world->contacts, key >> 1);
		const int mine = key & 1;
		for (int i = 0; i < contact->manifoldCount; i++) {
			const b3Manifold *touch = contact->manifolds + i;
			const b3Vec3 way = mine == 1 ? touch->normal : b3Neg(touch->normal);
			for (int k = 0; k < touch->pointCount; k++) {
				if (touch->points[k].separation < 0.02f && way.y > least && (!found || way.y > up->y)) {
					found = true;
					*up = way;
					*on = (uint32_t)contact->edges[mine ^ 1].bodyId;
				}
			}
		}
		key = contact->edges[mine].nextKey;
	}
	return found;
}

typedef struct Seen {
	b3Vec3 at, normal;
	float part;
	uint32_t body;
} Seen;
typedef struct Look {
	Seen seen;
	b3Vec3 way;
	bool grounds; // no people and no land
	bool ray;
} Look;
static float look(b3ShapeId shape, b3Pos point, b3Vec3 normal, float fraction, uint64_t material, int triangle, int child, void *context) {
	(void)material, (void)triangle, (void)child;
	Look *to = context;
	if (b3Shape_IsSensor(shape)) {
		return -1.0f;
	}
	const b3ShapeType type = b3Shape_GetType(shape);
	if (to->grounds && (type == b3_capsuleShape || type == b3_heightShape)) {
		return -1.0f;
	}
	// not what it starts in, nor a surface from behind
	if ((fraction <= 0.0f && !to->ray) || b3LengthSquared(normal) < 0.5f || b3Dot(normal, to->way) >= 0.0f) {
		return -1.0f;
	}
	if (to->seen.body == UINT32_MAX || fraction < to->seen.part || (fraction == to->seen.part && place_of(shape) < to->seen.body)) {
		to->seen = (Seen){ point, normal, fraction, place_of(shape) };
	}
	return fraction;
}
// The first body on the way, its place u32::MAX for none. grounds: only what one can stand on, but for land.
void pb_ray(uint32_t world, const b3Vec3 *from, const b3Vec3 *way, bool grounds, Seen *seen) {
	Look to = { .seen.body = UINT32_MAX, .way = *way, .grounds = grounds, .ray = true };
	b3World_CastRay(b3LoadWorldId(world), *from, *way, all(), look, &to);
	*seen = to.seen;
}
// The same for a shape (a ball, a box or a capsule) that goes there.
void pb_sweep(uint32_t world, uint32_t shape, const b3Vec3 *size, const b3Vec3 *from, const b3Quat *turn, const b3Vec3 *way, Seen *seen) {
	b3Vec3 points[8] = { { 0 } }, room[8];
	int count = 1;
	float radius = size->x;
	if (shape == BOX) {
		count = 8;
		radius = 0.0f;
		for (int i = 0; i < 8; i++) {
			points[i] = (b3Vec3){ i & 1 ? size->x : -size->x, i & 2 ? size->y : -size->y, i & 4 ? size->z : -size->z };
		}
	} else if (shape == CAPSULE) {
		count = 2;
		points[0].y = -size->y;
		points[1].y = size->y;
	}
	const b3ShapeProxy proxy = outline(points, count, radius, *turn, room);
	Look to = { .seen.body = UINT32_MAX, .way = *way };
	b3World_CastShape(b3LoadWorldId(world), *from, &proxy, *way, all(), look, &to);
	*seen = to.seen;
}

// For soft bodies. Every body with a shape in a box: the same one may be told of twice.
typedef struct Near {
	uint32_t *out;
	size_t most, count;
} Near;
static bool near_one(b3ShapeId shape, void *context) {
	Near *list = context;
	if (list->count < list->most) {
		list->out[list->count] = place_of(shape);
	}
	list->count++;
	return true;
}
size_t pb_near(uint32_t world, const b3Vec3 *low, const b3Vec3 *high, uint32_t *out, size_t most) {
	Near list = { out, most, 0 };
	b3World_OverlapAABB(b3LoadWorldId(world), (b3AABB){ *low, *high }, all(), near_one, &list);
	return list.count;
}
// A hull's faces, as planes told from its body.
size_t pb_planes(uint64_t body, b3Plane *out, size_t most) {
	const b3HullData *hull = b3Shape_GetHull(shape_of(body));
	for (int i = 0; i < hull->faceCount && (size_t)i < most; i++) {
		out[i] = b3GetHullPlanes(hull)[i];
	}
	return (size_t)hull->faceCount;
}
// A mesh's triangles in a box told from its body, three corners each.
typedef struct Corners {
	b3Vec3 *out;
	size_t most, count;
} Corners;
static bool corners_of(b3Vec3 a, b3Vec3 b, b3Vec3 c, int triangle, void *context) {
	(void)triangle;
	Corners *list = context;
	if (list->count + 3 <= list->most) {
		list->out[list->count] = a;
		list->out[list->count + 1] = b;
		list->out[list->count + 2] = c;
		list->count += 3;
	}
	return list->count + 3 <= list->most;
}
size_t pb_triangles(uint64_t body, const b3Vec3 *low, const b3Vec3 *high, b3Vec3 *out, size_t most) {
	const b3Mesh mesh = b3Shape_GetMesh(shape_of(body));
	Corners list = { out, most, 0 };
	b3QueryMesh(&mesh, (b3AABB){ *low, *high }, corners_of, &list);
	return list.count;
}

// kind: 0 ball, 1 hinge, 2 weld, 3 rope, 4 rod.
uint64_t pb_tie(uint32_t world, uint32_t kind, uint64_t a, uint64_t b, const b3Vec3 *at_a, const b3Vec3 *at_b, const b3Vec3 *axis, float length) {
	const b3WorldTransform p = b3Body_GetTransform(body_of(a)), q = b3Body_GetTransform(body_of(b));
	b3JointDef base = b3DefaultWeldJointDef().base;
	// a joint's frame: z along the axis
	const b3Quat frame = kind == 1 ? b3ComputeQuatBetweenUnitVectors((b3Vec3){ 0, 0, 1 }, *axis) : b3Quat_identity;
	base.bodyIdA = body_of(a);
	base.bodyIdB = body_of(b);
	base.localFrameA = (b3Transform){ b3InvTransformWorldPoint(p, *at_a), b3InvMulQuat(p.q, frame) };
	base.localFrameB = (b3Transform){ b3InvTransformWorldPoint(q, *at_b), b3InvMulQuat(q.q, frame) };
	const b3WorldId in = b3LoadWorldId(world);
	b3JointId joint;
	if (kind == 0) {
		b3SphericalJointDef def = b3DefaultSphericalJointDef();
		def.base = base;
		joint = b3CreateSphericalJoint(in, &def);
	} else if (kind == 1) {
		b3RevoluteJointDef def = b3DefaultRevoluteJointDef();
		def.base = base;
		joint = b3CreateRevoluteJoint(in, &def);
	} else if (kind == 2) {
		b3WeldJointDef def = b3DefaultWeldJointDef();
		def.base = base;
		joint = b3CreateWeldJoint(in, &def);
	} else {
		b3DistanceJointDef def = b3DefaultDistanceJointDef();
		def.base = base;
		def.length = length;
		if (kind == 3) {
			def.enableSpring = true; // of no strength: only the limit holds
			def.hertz = 0.0f;
			def.enableLimit = true;
			def.minLength = 0.0f;
			def.maxLength = length;
		}
		joint = b3CreateDistanceJoint(in, &def);
	}
	b3Joint_WakeBodies(joint);
	return b3StoreJointId(joint);
}
void pb_untie(uint64_t joint) { b3DestroyJoint(b3LoadJointId(joint), true); }
void pb_motor(uint64_t joint, float speed, float twist) {
	const b3JointId id = b3LoadJointId(joint);
	b3RevoluteJoint_EnableMotor(id, twist > 0.0f);
	b3RevoluteJoint_SetMotorSpeed(id, speed);
	b3RevoluteJoint_SetMaxMotorTorque(id, twist);
	b3Joint_WakeBodies(id);
}

// Everything in a world: its size, its picture, then how many shapes are beside it, and of each its kind, its size and itself.
// pb_drop takes it back.
typedef struct Saved {
	b3RecBuffer all;
} Saved;
// `here`: to be put back in this world soon, so of a mesh and of ground only where it is in memory. Its head is like theirs.
typedef struct Where {
	uint64_t version;
	uint64_t at;
	int byteCount;
} Where;
static bool is_big(const b3Shape *shape, int i) { return shape->id == i && (shape->type == b3_meshShape || shape->type == b3_heightShape); }
static const void **big(b3Shape *shape) { return shape->type == b3_meshShape ? (const void **)&shape->mesh.data : (const void **)&shape->heightField; }
Saved *pb_save(uint32_t world, const uint8_t **data, size_t *size, bool here) {
	Saved *saved = b3Alloc(sizeof(Saved));
	memset(saved, 0, sizeof(Saved));
	b3Recording *shapes = b3CreateRecording(0);
	b3RecBuffer picture = { 0 };
	b3World *of = b3GetWorldFromId(b3LoadWorldId(world));
	Where *where = here && of->shapes.count > 0 ? b3Alloc(of->shapes.count * sizeof(Where)) : NULL;
	for (int i = 0; where != NULL && i < of->shapes.count; i++) {
		b3Shape *shape = of->shapes.data + i;
		if (is_big(shape, i)) {
			memset(where + i, 0, sizeof(Where));
			where[i].at = (uint64_t)(uintptr_t)*big(shape);
			where[i].byteCount = sizeof(Where);
			*big(shape) = where + i;
		}
	}
	b3SerializeWorld(of, &picture, shapes);
	for (int i = 0; where != NULL && i < of->shapes.count; i++) {
		b3Shape *shape = of->shapes.data + i;
		if (is_big(shape, i)) {
			*big(shape) = (const void *)(uintptr_t)where[i].at;
		}
	}
	if (where != NULL) {
		b3Free(where, of->shapes.count * sizeof(Where));
	}
	const uint32_t bytes = (uint32_t)picture.size, count = (uint32_t)shapes->registry.entries.count;
	b3RecBufAppend(&saved->all, &bytes, 4);
	b3RecBufAppend(&saved->all, picture.data, picture.size);
	b3RecBufAppend(&saved->all, &count, 4);
	for (uint32_t i = 0; i < count; i++) {
		const b3GeometryEntry *one = shapes->registry.entries.data + i;
		const uint32_t head[2] = { (uint32_t)one->kind, (uint32_t)one->byteCount };
		b3RecBufAppend(&saved->all, head, 8);
		b3RecBufAppend(&saved->all, one->bytes, one->byteCount);
	}
	b3RecBufFree(&picture);
	b3DestroyRecording(shapes);
	*data = saved->all.data;
	*size = (size_t)saved->all.size;
	return saved;
}
void pb_drop(Saved *saved) {
	b3RecBufFree(&saved->all);
	b3Free(saved, sizeof(Saved));
}

// The shapes a loaded world looks at, to keep as long as it does.
typedef struct Slots {
	b3RegistrySlot *list;
	int count;
} Slots;
void pb_drop_slots(Slots *slots) {
	if (slots == NULL) {
		return;
	}
	for (int i = 0; i < slots->count; i++) {
		if (slots->list[i].bytes != NULL) {
			b3Free(slots->list[i].bytes, (size_t)slots->list[i].byteCount);
		}
	}
	if (slots->list != NULL) {
		b3Free(slots->list, (size_t)slots->count * sizeof(b3RegistrySlot));
	}
	b3Free(slots, sizeof(Slots));
}
// Puts back what pb_save gave. NULL if it cannot: the world is then good only for freeing.
Slots *pb_load(uint32_t world, const uint8_t *data, size_t size, bool here) {
	uint32_t bytes, count;
	if (size < 8) {
		return NULL;
	}
	memcpy(&bytes, data, 4);
	if (bytes > size - 8) {
		return NULL;
	}
	size_t at = 4 + (size_t)bytes;
	memcpy(&count, data + at, 4);
	at += 4;
	if (count > (size - at) / 8) {
		return NULL;
	}
	Slots *slots = b3Alloc(sizeof(Slots));
	*slots = (Slots){ NULL, (int)count };
	if (count > 0) {
		slots->list = b3Alloc(count * sizeof(b3RegistrySlot));
		memset(slots->list, 0, count * sizeof(b3RegistrySlot));
	}
	bool good = true;
	for (uint32_t i = 0; i < count && good; i++) {
		uint32_t head[2];
		good = size - at >= 8;
		if (good) {
			memcpy(head, data + at, 8);
			at += 8;
			good = head[1] > 0 && head[1] <= size - at;
		}
		if (good) {
			b3RegistrySlot *slot = slots->list + i;
			slot->kind = (b3GeometryKind)head[0];
			slot->byteCount = (int)head[1];
			slot->bytes = b3Alloc(head[1]);
			memcpy(slot->bytes, data + at, head[1]);
			at += head[1];
		}
	}
	if (good) {
		b3RecReader reader;
		memset(&reader, 0, sizeof(reader));
		reader.replayWorldId = b3LoadWorldId(world);
		reader.ok = true;
		reader.slots = slots->list;
		reader.slotCount = slots->count;
		b3World *to = b3GetWorldFromId(b3LoadWorldId(world));
		good = b3DeserializeIntoShell(data + 4, (int)bytes, to, &reader);
		for (int i = 0; good && here && i < to->shapes.count; i++) {
			b3Shape *shape = to->shapes.data + i;
			if (is_big(shape, i)) {
				*big(shape) = (const void *)(uintptr_t)((const Where *)*big(shape))->at;
			}
		}
	}
	if (!good) {
		pb_drop_slots(slots);
		return NULL;
	}
	return slots;
}

#ifdef __wasm__
// Pages: what Box3D asks of a C library, from Rust's memory (web.rs) and nothing else. Its memory calls are in Rust's own runtime.
// Nothing is printed, no file is opened, and there is one thread.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
FILE *stderr, *stdout;
int printf(const char *f, ...) { (void)f; return 0; }
int vprintf(const char *f, va_list a) { (void)f, (void)a; return 0; }
int puts(const char *f) { (void)f; return 0; }
int putchar(int c) { return c; }
int fprintf(FILE *o, const char *f, ...) { (void)o, (void)f; return 0; }
int vfprintf(FILE *o, const char *f, va_list a) { (void)o, (void)f, (void)a; return 0; }
int fputs(const char *s, FILE *o) { (void)s, (void)o; return 0; }
int fputc(int c, FILE *o) { (void)o; return c; }
int snprintf(char *to, size_t n, const char *f, ...) { (void)f; if (n) *to = 0; return 0; }
int vsnprintf(char *to, size_t n, const char *f, va_list a) { (void)f, (void)a; if (n) *to = 0; return 0; }
int fscanf(FILE *o, const char *f, ...) { (void)o, (void)f; return 0; }
int fflush(FILE *o) { (void)o; return 0; }
FILE *fopen(const char *a, const char *b) { (void)a, (void)b; return NULL; }
int fclose(FILE *o) { (void)o; return 0; }
size_t fread(void *a, size_t b, size_t c, FILE *o) { (void)a, (void)b, (void)c, (void)o; return 0; }
size_t fwrite(const void *a, size_t b, size_t c, FILE *o) { (void)a, (void)b, (void)c, (void)o; return 0; }
int fseek(FILE *o, long a, int b) { (void)o, (void)a, (void)b; return -1; }
long ftell(FILE *o) { (void)o; return 0; }
void exit(int code) { (void)code; __builtin_trap(); }
void abort(void) { __builtin_trap(); }
int strcmp(const char *a, const char *b) {
	for (; *a && *a == *b; a++, b++) {}
	return (unsigned char)*a - (unsigned char)*b;
}
int abs(int x) { return x < 0 ? -x : x; }
void *cw_room(size_t bytes);
void cw_free(void *room, size_t bytes);
// the place Rust gave and the size are kept just before each piece
void *aligned_alloc(size_t align, size_t bytes) {
	align = align < 16 ? 16 : align;
	const size_t whole = bytes + align + 16;
	char *room = cw_room(whole);
	char *at = (char *)(((uintptr_t)room + 16 + align - 1) & ~(uintptr_t)(align - 1));
	((void **)at)[-1] = room;
	((size_t *)at)[-2] = whole;
	return at;
}
void *malloc(size_t bytes) { return aligned_alloc(16, bytes); }
int posix_memalign(void **out, size_t align, size_t bytes) { *out = aligned_alloc(align, bytes); return 0; }
void free(void *at) {
	if (at != NULL) {
		cw_free(((void **)at)[-1], ((size_t *)at)[-2]);
	}
}
// exact, by IEEE's rule: the same bits as any machine's. Box3D asks it for angles of a few turns at most.
float remainderf(float a, float b) { return (float)((double)a - __builtin_rint((double)a / b) * (double)b); }
float nextafterf(float x, float to) {
	if (x != x || to != to || x == to) {
		return x != x || to != to ? x + to : to;
	}
	union { float f; uint32_t i; } u = { x };
	if (x == 0.0f) {
		u.i = to > 0.0f ? 1 : 0x80000001u;
	} else {
		u.i += (x < to) == (x > 0.0f) ? 1 : -1;
	}
	return u.f;
}
// how long things take is not asked
uint64_t b3GetTicks(void) { return 0; }
float b3GetMilliseconds(uint64_t ticks) { (void)ticks; return 0.0f; }
float b3GetMillisecondsAndReset(uint64_t *ticks) { (void)ticks; return 0.0f; }
void b3Yield(void) {}
void b3Sleep(int milliseconds) { (void)milliseconds; }
b3Mutex *b3CreateMutex(void) { return (b3Mutex *)b3Alloc(16); }
void b3DestroyMutex(b3Mutex *m) { b3Free(m, 16); }
void b3LockMutex(b3Mutex *m) { (void)m; }
void b3UnlockMutex(b3Mutex *m) { (void)m; }
b3Semaphore *b3CreateSemaphore(int n) { (void)n; return (b3Semaphore *)b3Alloc(16); }
void b3DestroySemaphore(b3Semaphore *m) { b3Free(m, 16); }
void b3WaitSemaphore(b3Semaphore *m) { (void)m; }
void b3SignalSemaphore(b3Semaphore *m) { (void)m; }
b3Thread *b3CreateThread(b3ThreadFunction *f, void *c, const char *n) { (void)f, (void)c, (void)n; __builtin_trap(); }
void b3JoinThread(b3Thread *t) { (void)t; }
#endif
