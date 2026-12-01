// The functions of Embree that Godot calls (modules/raycast), over a tree of
// boxes of their own. Embree itself is SSE throughout, and keeps pointers in
// integers; cmd/cc builds neither.

#include <embree4/rtcore.h>

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <atomic>
#include <mutex>
#include <vector>

struct RTCDeviceTy {
	std::atomic<int> refs{ 1 };
	RTCErrorFunction error = nullptr;
	void *error_user = nullptr;
};

namespace {

struct Attribute {
	std::vector<float> own; // of rtcSetNewGeometryBuffer
	unsigned int components = 0;
};

struct Triangle {
	float v0[3], e1[3], e2[3];
	unsigned int geom, prim;
};

struct Node {
	float lo[3], hi[3];
	int first; // of a leaf's triangles, or the right child (the left one is next)
	int count; // of a leaf's triangles; 0: not a leaf
};

struct Ref {
	float lo[3], hi[3], mid[3];
	int tri;
};

unsigned int format_components(RTCFormat p_format) {
	return (unsigned int)p_format - (unsigned int)RTC_FORMAT_FLOAT + 1;
}

} // namespace

struct RTCGeometryTy {
	std::atomic<int> refs{ 1 };
	std::atomic<bool> enabled{ true };
	const float *vertices = nullptr;
	size_t vertex_stride = 0; // in floats
	size_t vertex_count = 0;
	const uint32_t *indices = nullptr;
	size_t index_stride = 0; // in integers
	size_t triangle_count = 0;
	std::vector<float> own_vertices;
	std::vector<uint32_t> own_indices;
	std::vector<Attribute> attributes;
	RTCFilterFunctionN filter = nullptr;
	void *user = nullptr;
};

struct RTCSceneTy {
	std::atomic<int> refs{ 1 };
	std::mutex mutex;
	std::vector<RTCGeometry> geometries;
	std::vector<Triangle> triangles;
	std::vector<Node> nodes;
};

namespace {

void release(RTCGeometry p_geometry) {
	if (p_geometry && p_geometry->refs.fetch_sub(1) == 1) {
		delete p_geometry;
	}
}

// build makes the node of the references from p_from to p_to, and those below.
void build(RTCSceneTy &r_scene, std::vector<Ref> &r_refs, std::vector<Triangle> &r_sorted, int p_from, int p_to) {
	const int at = (int)r_scene.nodes.size();
	r_scene.nodes.push_back(Node());
	Node n;
	float mlo[3], mhi[3];
	for (int a = 0; a < 3; a++) {
		n.lo[a] = mlo[a] = INFINITY;
		n.hi[a] = mhi[a] = -INFINITY;
	}
	for (int i = p_from; i < p_to; i++) {
		const Ref &r = r_refs[i];
		for (int a = 0; a < 3; a++) {
			n.lo[a] = fminf(n.lo[a], r.lo[a]);
			n.hi[a] = fmaxf(n.hi[a], r.hi[a]);
			mlo[a] = fminf(mlo[a], r.mid[a]);
			mhi[a] = fmaxf(mhi[a], r.mid[a]);
		}
	}
	int axis = 0;
	for (int a = 1; a < 3; a++) {
		if (mhi[a] - mlo[a] > mhi[axis] - mlo[axis]) {
			axis = a;
		}
	}
	const int count = p_to - p_from;
	const float width = mhi[axis] - mlo[axis];
	int split = -1;
	if (count > 2 && width > 0) {
		// The cheapest of the splits between bins (the surface area heuristic).
		const int BINS = 16;
		struct Bin {
			float lo[3], hi[3];
			int n;
		};
		Bin bins[BINS];
		for (int b = 0; b < BINS; b++) {
			for (int a = 0; a < 3; a++) {
				bins[b].lo[a] = INFINITY;
				bins[b].hi[a] = -INFINITY;
			}
			bins[b].n = 0;
		}
		for (int i = p_from; i < p_to; i++) {
			const Ref &r = r_refs[i];
			int b = (int)((r.mid[axis] - mlo[axis]) / width * BINS);
			b = b < 0 ? 0 : (b >= BINS ? BINS - 1 : b);
			for (int a = 0; a < 3; a++) {
				bins[b].lo[a] = fminf(bins[b].lo[a], r.lo[a]);
				bins[b].hi[a] = fmaxf(bins[b].hi[a], r.hi[a]);
			}
			bins[b].n++;
		}
		float right_cost[BINS];
		for (int side = 0; side < 2; side++) {
			float lo[3] = { INFINITY, INFINITY, INFINITY }, hi[3] = { -INFINITY, -INFINITY, -INFINITY };
			int k = 0;
			float best_cost = INFINITY;
			for (int j = 0; j < BINS - 1; j++) {
				const int b = side == 0 ? BINS - 1 - j : j;
				for (int a = 0; a < 3; a++) {
					lo[a] = fminf(lo[a], bins[b].lo[a]);
					hi[a] = fmaxf(hi[a], bins[b].hi[a]);
				}
				k += bins[b].n;
				const float x = hi[0] - lo[0], y = hi[1] - lo[1], z = hi[2] - lo[2];
				const float cost = k == 0 ? 0 : (x * y + y * z + z * x) * k;
				if (side == 0) {
					right_cost[b] = k == 0 ? INFINITY : cost;
				} else if (k != 0 && cost + right_cost[b + 1] < best_cost) {
					best_cost = cost + right_cost[b + 1];
					split = b;
				}
			}
		}
		if (split >= 0) {
			int i = p_from, j = p_to;
			while (i < j) {
				int b = (int)((r_refs[i].mid[axis] - mlo[axis]) / width * BINS);
				b = b < 0 ? 0 : (b >= BINS ? BINS - 1 : b);
				if (b <= split) {
					i++;
				} else {
					j--;
					Ref t = r_refs[i];
					r_refs[i] = r_refs[j];
					r_refs[j] = t;
				}
			}
			split = i > p_from && i < p_to ? i : -1;
		}
	}
	if (split < 0 && count > 8) {
		split = p_from + count / 2; // all in one place: halves
	}
	if (split < 0) {
		n.first = (int)r_sorted.size();
		n.count = count;
		for (int i = p_from; i < p_to; i++) {
			r_sorted.push_back(r_scene.triangles[r_refs[i].tri]);
		}
		r_scene.nodes[at] = n;
		return;
	}
	build(r_scene, r_refs, r_sorted, p_from, split);
	n.first = (int)r_scene.nodes.size();
	n.count = 0;
	r_scene.nodes[at] = n;
	build(r_scene, r_refs, r_sorted, split, p_to);
}

struct Query {
	float org[3], dir[3], inv[3];
	float tnear, tfar;
	unsigned int mask;
	RTCHit hit;
};

// enter is where the ray of p_q enters the node's box, or infinity.
inline float enter(const Query &p_q, const Node &p_n) {
	float t0 = p_q.tnear, t1 = p_q.tfar;
	for (int a = 0; a < 3; a++) {
		float x = (p_n.lo[a] - p_q.org[a]) * p_q.inv[a];
		float y = (p_n.hi[a] - p_q.org[a]) * p_q.inv[a];
		if (x > y) {
			const float z = x;
			x = y;
			y = z;
		}
		// (A ray in the plane of a side gives a NaN, which limits nothing.)
		if (x > t0) {
			t0 = x;
		}
		if (y * 1.0000004f < t1) {
			t1 = y * 1.0000004f;
		}
	}
	return t0 <= t1 ? t0 : INFINITY;
}

void intersect_triangle(const RTCSceneTy &p_scene, const Triangle &p_t, Query &r_q, RTCRayQueryContext *p_context) {
	// Möller and Trumbore's.
	const float *d = r_q.dir;
	const float p[3] = {
		d[1] * p_t.e2[2] - d[2] * p_t.e2[1],
		d[2] * p_t.e2[0] - d[0] * p_t.e2[2],
		d[0] * p_t.e2[1] - d[1] * p_t.e2[0],
	};
	const float det = p_t.e1[0] * p[0] + p_t.e1[1] * p[1] + p_t.e1[2] * p[2];
	if (det == 0) {
		return;
	}
	const float inv = 1.0f / det;
	const float s[3] = { r_q.org[0] - p_t.v0[0], r_q.org[1] - p_t.v0[1], r_q.org[2] - p_t.v0[2] };
	const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
	if (!(u >= 0 && u <= 1)) {
		return;
	}
	const float q[3] = {
		s[1] * p_t.e1[2] - s[2] * p_t.e1[1],
		s[2] * p_t.e1[0] - s[0] * p_t.e1[2],
		s[0] * p_t.e1[1] - s[1] * p_t.e1[0],
	};
	const float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
	if (!(v >= 0 && u + v <= 1)) {
		return;
	}
	const float t = (p_t.e2[0] * q[0] + p_t.e2[1] * q[1] + p_t.e2[2] * q[2]) * inv;
	if (!(t >= r_q.tnear && t <= r_q.tfar)) {
		return;
	}
	RTCHit hit;
	hit.Ng_x = p_t.e1[1] * p_t.e2[2] - p_t.e1[2] * p_t.e2[1];
	hit.Ng_y = p_t.e1[2] * p_t.e2[0] - p_t.e1[0] * p_t.e2[2];
	hit.Ng_z = p_t.e1[0] * p_t.e2[1] - p_t.e1[1] * p_t.e2[0];
	hit.u = u;
	hit.v = v;
	hit.primID = p_t.prim;
	hit.geomID = p_t.geom;
	hit.instID[0] = RTC_INVALID_GEOMETRY_ID;
	const RTCGeometryTy *geom = p_scene.geometries[p_t.geom];
	if (geom->filter) {
		RTCRay ray;
		ray.org_x = r_q.org[0];
		ray.org_y = r_q.org[1];
		ray.org_z = r_q.org[2];
		ray.tnear = r_q.tnear;
		ray.dir_x = r_q.dir[0];
		ray.dir_y = r_q.dir[1];
		ray.dir_z = r_q.dir[2];
		ray.time = 0;
		ray.tfar = t;
		ray.mask = r_q.mask;
		ray.id = 0;
		ray.flags = 0;
		int valid = -1;
		RTCFilterFunctionNArguments args;
		args.valid = &valid;
		args.geometryUserPtr = geom->user;
		args.context = p_context;
		args.ray = (RTCRayN *)&ray;
		args.hit = (RTCHitN *)&hit;
		args.N = 1;
		geom->filter(&args);
		if (valid == 0) {
			return;
		}
	}
	r_q.tfar = t;
	r_q.hit = hit;
}

void intersect(const RTCSceneTy &p_scene, Query &r_q, RTCRayQueryContext *p_context) {
	r_q.hit.geomID = RTC_INVALID_GEOMETRY_ID;
	if (p_scene.nodes.empty()) {
		return;
	}
	for (int a = 0; a < 3; a++) {
		r_q.inv[a] = 1.0f / r_q.dir[a];
	}
	const Node *nodes = p_scene.nodes.data();
	const Triangle *triangles = p_scene.triangles.data();
	int stack[128];
	float from[128];
	int n = 0;
	int at = 0;
	if (enter(r_q, nodes[0]) == INFINITY) {
		return;
	}
	for (;;) {
		const Node &node = nodes[at];
		if (node.count > 0) {
			for (int i = 0; i < node.count; i++) {
				intersect_triangle(p_scene, triangles[node.first + i], r_q, p_context);
			}
		} else {
			int l = at + 1, r = node.first;
			float tl = enter(r_q, nodes[l]), tr = enter(r_q, nodes[r]);
			if (tr < tl) {
				const int i = l;
				l = r;
				r = i;
				const float t = tl;
				tl = tr;
				tr = t;
			}
			if (tl != INFINITY) {
				if (tr != INFINITY && n < 128) {
					stack[n] = r;
					from[n] = tr;
					n++;
				}
				at = l;
				continue;
			}
		}
		do {
			if (n == 0) {
				return;
			}
			n--;
		} while (from[n] > r_q.tfar);
		at = stack[n];
	}
}

} // namespace

RTC_API_EXTERN_C RTCDevice rtcNewDevice(const char *config) {
	return new RTCDeviceTy;
}

RTC_API_EXTERN_C void rtcReleaseDevice(RTCDevice device) {
	if (device && device->refs.fetch_sub(1) == 1) {
		delete device;
	}
}

RTC_API_EXTERN_C void rtcSetDeviceErrorFunction(RTCDevice device, RTCErrorFunction error, void *userPtr) {
	device->error = error;
	device->error_user = userPtr;
}

RTC_API_EXTERN_C RTCScene rtcNewScene(RTCDevice device) {
	return new RTCSceneTy;
}

RTC_API_EXTERN_C void rtcReleaseScene(RTCScene scene) {
	if (scene && scene->refs.fetch_sub(1) == 1) {
		for (RTCGeometry g : scene->geometries) {
			release(g);
		}
		delete scene;
	}
}

RTC_API_EXTERN_C void rtcSetSceneBuildQuality(RTCScene scene, enum RTCBuildQuality quality) {
}

RTC_API_EXTERN_C RTCGeometry rtcNewGeometry(RTCDevice device, enum RTCGeometryType type) {
	return new RTCGeometryTy;
}

RTC_API_EXTERN_C void rtcReleaseGeometry(RTCGeometry geometry) {
	release(geometry);
}

RTC_API_EXTERN_C void rtcCommitGeometry(RTCGeometry geometry) {
}

RTC_API_EXTERN_C void rtcSetSharedGeometryBuffer(RTCGeometry geometry, enum RTCBufferType type, unsigned int slot, enum RTCFormat format, const void *ptr, size_t byteOffset, size_t byteStride, size_t itemCount) {
	if (type == RTC_BUFFER_TYPE_VERTEX) {
		geometry->vertices = (const float *)((const char *)ptr + byteOffset);
		geometry->vertex_stride = byteStride / sizeof(float);
		geometry->vertex_count = itemCount;
	} else if (type == RTC_BUFFER_TYPE_INDEX) {
		geometry->indices = (const uint32_t *)((const char *)ptr + byteOffset);
		geometry->index_stride = byteStride / sizeof(uint32_t);
		geometry->triangle_count = itemCount;
	}
}

RTC_API_EXTERN_C void *rtcSetNewGeometryBuffer(RTCGeometry geometry, enum RTCBufferType type, unsigned int slot, enum RTCFormat format, size_t byteStride, size_t itemCount) {
	switch (type) {
		case RTC_BUFFER_TYPE_VERTEX:
			geometry->own_vertices.resize(byteStride / sizeof(float) * itemCount + 1);
			geometry->vertices = geometry->own_vertices.data();
			geometry->vertex_stride = byteStride / sizeof(float);
			geometry->vertex_count = itemCount;
			return geometry->own_vertices.data();
		case RTC_BUFFER_TYPE_INDEX:
			geometry->own_indices.resize(byteStride / sizeof(uint32_t) * itemCount + 1);
			geometry->indices = geometry->own_indices.data();
			geometry->index_stride = byteStride / sizeof(uint32_t);
			geometry->triangle_count = itemCount;
			return geometry->own_indices.data();
		case RTC_BUFFER_TYPE_VERTEX_ATTRIBUTE: {
			if (slot >= geometry->attributes.size()) {
				geometry->attributes.resize(slot + 1);
			}
			Attribute &a = geometry->attributes[slot];
			a.components = format_components(format);
			a.own.resize(byteStride / sizeof(float) * itemCount + 1);
			return a.own.data();
		}
		default:
			return nullptr;
	}
}

RTC_API_EXTERN_C void rtcSetGeometryVertexAttributeCount(RTCGeometry geometry, unsigned int vertexAttributeCount) {
	geometry->attributes.resize(vertexAttributeCount);
}

RTC_API_EXTERN_C void rtcSetGeometryUserData(RTCGeometry geometry, void *ptr) {
	geometry->user = ptr;
}

RTC_API_EXTERN_C void rtcSetGeometryIntersectFilterFunction(RTCGeometry geometry, RTCFilterFunctionN filter) {
	geometry->filter = filter;
}

RTC_API_EXTERN_C void rtcAttachGeometryByID(RTCScene scene, RTCGeometry geometry, unsigned int geomID) {
	std::lock_guard<std::mutex> lock(scene->mutex);
	if (geomID >= scene->geometries.size()) {
		scene->geometries.resize(geomID + 1, nullptr);
	}
	geometry->refs.fetch_add(1);
	release(scene->geometries[geomID]);
	scene->geometries[geomID] = geometry;
}

RTC_API_EXTERN_C unsigned int rtcAttachGeometry(RTCScene scene, RTCGeometry geometry) {
	unsigned int id = 0;
	{
		std::lock_guard<std::mutex> lock(scene->mutex);
		while (id < scene->geometries.size() && scene->geometries[id]) {
			id++;
		}
	}
	rtcAttachGeometryByID(scene, geometry, id);
	return id;
}

RTC_API_EXTERN_C RTCGeometry rtcGetGeometry(RTCScene scene, unsigned int geomID) {
	return geomID < scene->geometries.size() ? scene->geometries[geomID] : nullptr;
}

RTC_API_EXTERN_C void rtcEnableGeometry(RTCGeometry geometry) {
	if (geometry) {
		geometry->enabled = true;
	}
}

RTC_API_EXTERN_C void rtcDisableGeometry(RTCGeometry geometry) {
	if (geometry) {
		geometry->enabled = false;
	}
}

RTC_API_EXTERN_C void rtcCommitScene(RTCScene scene) {
	std::lock_guard<std::mutex> lock(scene->mutex);
	scene->triangles.clear();
	scene->nodes.clear();
	std::vector<Ref> refs;
	for (unsigned int g = 0; g < scene->geometries.size(); g++) {
		const RTCGeometryTy *geom = scene->geometries[g];
		if (!geom || !geom->enabled) {
			continue;
		}
		for (size_t i = 0; i < geom->triangle_count; i++) {
			const uint32_t *idx = geom->indices + i * geom->index_stride;
			if (idx[0] >= geom->vertex_count || idx[1] >= geom->vertex_count || idx[2] >= geom->vertex_count) {
				continue;
			}
			const float *a = geom->vertices + idx[0] * geom->vertex_stride;
			const float *b = geom->vertices + idx[1] * geom->vertex_stride;
			const float *c = geom->vertices + idx[2] * geom->vertex_stride;
			Triangle t;
			Ref r;
			bool finite = true;
			for (int k = 0; k < 3; k++) {
				t.v0[k] = a[k];
				t.e1[k] = b[k] - a[k];
				t.e2[k] = c[k] - a[k];
				r.lo[k] = fminf(a[k], fminf(b[k], c[k]));
				r.hi[k] = fmaxf(a[k], fmaxf(b[k], c[k]));
				r.mid[k] = (r.lo[k] + r.hi[k]) * 0.5f;
				finite = finite && isfinite(t.e1[k]) && isfinite(t.e2[k]) && isfinite(r.mid[k]);
			}
			if (!finite) {
				continue;
			}
			t.geom = g;
			t.prim = (unsigned int)i;
			r.tri = (int)scene->triangles.size();
			scene->triangles.push_back(t);
			refs.push_back(r);
		}
	}
	if (refs.empty()) {
		return;
	}
	std::vector<Triangle> sorted;
	sorted.reserve(refs.size());
	build(*scene, refs, sorted, 0, (int)refs.size());
	scene->triangles.swap(sorted);
}

RTC_API_EXTERN_C void rtcInterpolate(const struct RTCInterpolateArguments *args) {
	const RTCGeometryTy *geom = args->geometry;
	if (!geom || !args->P || args->primID >= geom->triangle_count) {
		return;
	}
	const uint32_t *idx = geom->indices + args->primID * geom->index_stride;
	const float w = 1.0f - args->u - args->v;
	const float *data = nullptr;
	size_t stride = 0, size = 0;
	if (args->bufferType == RTC_BUFFER_TYPE_VERTEX) {
		data = geom->vertices;
		stride = geom->vertex_stride;
		size = geom->vertex_count * stride;
	} else if (args->bufferType == RTC_BUFFER_TYPE_VERTEX_ATTRIBUTE && args->bufferSlot < geom->attributes.size()) {
		const Attribute &a = geom->attributes[args->bufferSlot];
		if (a.own.empty()) {
			return;
		}
		data = a.own.data();
		stride = a.components;
		size = a.own.size() - 1;
	}
	for (unsigned int k = 0; k < args->valueCount; k++) {
		const size_t x = idx[0] * stride + k, y = idx[1] * stride + k, z = idx[2] * stride + k;
		if (x < size && y < size && z < size) {
			args->P[k] = w * data[x] + args->u * data[y] + args->v * data[z];
		}
	}
}

RTC_API_EXTERN_C void rtcIntersect1(RTCScene scene, struct RTCRayHit *rayhit, struct RTCIntersectArguments *args) {
	Query q;
	q.org[0] = rayhit->ray.org_x;
	q.org[1] = rayhit->ray.org_y;
	q.org[2] = rayhit->ray.org_z;
	q.dir[0] = rayhit->ray.dir_x;
	q.dir[1] = rayhit->ray.dir_y;
	q.dir[2] = rayhit->ray.dir_z;
	q.tnear = rayhit->ray.tnear;
	q.tfar = rayhit->ray.tfar;
	q.mask = rayhit->ray.mask;
	intersect(*scene, q, args ? args->context : nullptr);
	if (q.hit.geomID != RTC_INVALID_GEOMETRY_ID) {
		rayhit->ray.tfar = q.tfar;
		rayhit->hit = q.hit;
	}
}

RTC_API_EXTERN_C void rtcIntersect16(const int *valid, RTCScene scene, struct RTCRayHit16 *rayhit, struct RTCIntersectArguments *args) {
	for (int i = 0; i < 16; i++) {
		if (!valid[i]) {
			continue;
		}
		Query q;
		q.org[0] = rayhit->ray.org_x[i];
		q.org[1] = rayhit->ray.org_y[i];
		q.org[2] = rayhit->ray.org_z[i];
		q.dir[0] = rayhit->ray.dir_x[i];
		q.dir[1] = rayhit->ray.dir_y[i];
		q.dir[2] = rayhit->ray.dir_z[i];
		q.tnear = rayhit->ray.tnear[i];
		q.tfar = rayhit->ray.tfar[i];
		q.mask = rayhit->ray.mask[i];
		intersect(*scene, q, args ? args->context : nullptr);
		if (q.hit.geomID != RTC_INVALID_GEOMETRY_ID) {
			rayhit->ray.tfar[i] = q.tfar;
			rayhit->hit.Ng_x[i] = q.hit.Ng_x;
			rayhit->hit.Ng_y[i] = q.hit.Ng_y;
			rayhit->hit.Ng_z[i] = q.hit.Ng_z;
			rayhit->hit.u[i] = q.hit.u;
			rayhit->hit.v[i] = q.hit.v;
			rayhit->hit.primID[i] = q.hit.primID;
			rayhit->hit.geomID[i] = q.hit.geomID;
			rayhit->hit.instID[0][i] = q.hit.instID[0];
		}
	}
}
