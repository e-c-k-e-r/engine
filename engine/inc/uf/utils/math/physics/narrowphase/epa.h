#pragma once

#include "../structs.h"

namespace impl {
	// the most vertices a face the manifold is clipped with has: a box's is 4, a hull's can be any convex polygon (a cylinder's cap), cut down to this
	constexpr int MAX_SUPPORT_FACE = 12;
	// a manifold has a handful of contacts, the ones that hold a body up: one at the deepest, one the farthest from it, and one on each side of the line between them (the most the area they
	// make). Points that are the same point (what the faces of two triangles of a mesh both clipped to) go first. Only the points from `first` are looked at
	void reduceContacts( uf::stl::vector<pod::Contact>& points, size_t first, size_t maxCount = 4 );
	void addOrRemoveBorder( uf::stl::vector<std::pair<pod::SupportPoint, pod::SupportPoint>>& edges, std::pair<pod::SupportPoint, pod::SupportPoint> e);
	bool isValidSimplex( const pod::Simplex& s );
	pod::Face makeFace( const pod::SupportPoint& a, const pod::SupportPoint& b, const pod::SupportPoint& c, const pod::Vector3f& interior );
	void getSupportFace( const pod::PhysicsBody& body, const pod::Vector3f& dir, pod::Vector3f outPoly[MAX_SUPPORT_FACE], int& outCount );
	bool generateClippingManifold( const pod::PhysicsBody& a, const pod::PhysicsBody& b, const pod::Contact& contact, pod::Manifold& manifold );
	uf::stl::vector<pod::Face> initialPolytope( const pod::Simplex& s, const pod::Vector3f& interior );
	void expandPolytope( uf::stl::vector<pod::Face>& faces, const pod::SupportPoint& p, const pod::Vector3f& interior );

	pod::Contact epa( const pod::PhysicsBody& a, const pod::PhysicsBody& b, const pod::Simplex& simplex, uint32_t maxIterations = 64 );
}