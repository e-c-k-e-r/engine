#if UF_USE_VALVE
#include <uf/ext/valve/bsp.h>
#include <uf/ext/valve/mdl.h>
#include <uf/ext/valve/vtf.h>
#include <uf/ext/valve/vpk.h>
#include <uf/ext/valve/common.h>
#include <uf/utils/memory/memcpy.h>

namespace impl {
#pragma pack(push, 1)
	struct mstudiomesh_t {
		int32_t material;
		int32_t modelindex;
		int32_t numvertices;
		int32_t vertexoffset;
		int32_t flexes;
		int32_t flexindex;
		int32_t materialtype;
		int32_t materialparam;
		int32_t meshid;
		pod::Vector3f center;
		int32_t vertexdata_ptr;
		int32_t vertexdata_lod[8];
		uint8_t pad[32];
	};

	struct mstudiomodel_t {
		char name[64];
		int32_t type;
		float boundingradius;
		int32_t nummeshes;
		int32_t meshindex;
		int32_t numvertices;
		int32_t vertexindex;
		int32_t tangentsindex;
		uint8_t pad[56];
	};

	struct mstudiobodyparts_t {
		int32_t sznameindex;
		int32_t nummodels;
		int32_t base;
		int32_t modelindex;
	};

	struct mstudiobone_t {
		int32_t sznameindex;
		int32_t parent;
		int32_t bonecontroller[6];
		pod::Vector3f pos;
		pod::Vector4f quat;
		pod::Vector3f rot;
		pod::Vector3f posscale;
		pod::Vector3f rotscale;
		float poseToBone[12];
		pod::Vector4f qAlignment;
		int32_t flags;
		int32_t proctype;
		int32_t procindex;
		int32_t physicsbone;
		int32_t surfacepropidx;
		int32_t contents;
		int32_t unused[8];
	};
	static_assert( sizeof(mstudiobone_t) == 216, "mstudiobone_t is 216 bytes in the files" );

	struct vertexFileHeader_t {
		int32_t magic;
		int32_t version;
		int32_t checksum;
		int32_t numLODs;
		int32_t numLODVertexes[8];
		int32_t numFixups;
		int32_t fixupTableStart;
		int32_t vertexDataStart;
		int32_t tangentDataStart;
	};

	struct vertexFileFixup_t {
		int32_t lod;
		int32_t sourceVertexID;
		int32_t numVertexes;
	};

	struct mstudioboneweight_t {
		float weight[3];
		int8_t bone[3];
		uint8_t numbones;
	};

	struct mstudiovertex_t {
		mstudioboneweight_t m_BoneWeights;
		pod::Vector3f m_vecPosition;
		pod::Vector3f m_vecNormal;
		pod::Vector2f m_vecTexCoord;
	};

	struct studiohdr_t {
		int32_t magic; // "IDST" (0x54534449)
		int32_t version;
		int32_t checksum;
		char name[64];
		int32_t dataLength;

		pod::Vector3f eyeposition;
		pod::Vector3f illumposition;
		pod::Vector3f hull_min, hull_max;
		pod::Vector3f view_bbmin, view_bbmax;

		int32_t flags;
		int32_t numbones;
		int32_t boneindex;
		int32_t numbonecontrollers;
		int32_t bonecontrollerindex;
		int32_t numhitboxsets;
		int32_t hitboxsetindex;
		int32_t numlocalanim;
		int32_t localanimindex;
		int32_t numlocalseq;
		int32_t localseqindex;
		int32_t activitylistversion;
		int32_t eventsindexed;
		int32_t numtextures;
		int32_t textureindex;
		int32_t numcdtextures;
		int32_t cdtextureindex;
		int32_t numskinref;
		int32_t numskinfamilies;
		int32_t skinindex;
		int32_t numbodyparts;
		int32_t bodypartindex;
		int32_t numlocalattachments;
		int32_t localattachmentindex;
		int32_t numlocalnodes;
		int32_t localnodeindex;
		int32_t localnodenameindex;
		int32_t numflexdesc;
		int32_t flexdescindex;
		int32_t numflexcontrollers;
		int32_t flexcontrollerindex;
		int32_t numflexrules;
		int32_t flexruleindex;
		int32_t numikchains;
		int32_t ikchainindex;
		int32_t nummouths;
		int32_t mouthindex;
		int32_t numlocalposeparameters;
		int32_t localposeparamindex;
		int32_t surfacepropindex;
		int32_t keyvalueindex;
		int32_t keyvaluesize;
		int32_t numlocalikautoplaylocks;
		int32_t localikautoplaylockindex;

		float mass;
		int32_t contents;

		// etc
	};

	struct vtxVertex_t {
		uint8_t boneWeightIndex[3];
		uint8_t numBones;
		uint16_t origMeshVertID;
		int8_t boneID[3];
	};

	struct vtxStrip_t {
		int32_t numIndices;
		int32_t indexOffset;
		int32_t numVerts;
		int32_t vertOffset;
		int16_t numBones;
		uint8_t flags;
		int32_t numBoneStateChanges;
		int32_t boneStateChangeOffset;
	};

	struct vtxStripGroup_t {
		int32_t numVerts;
		int32_t vertOffset;
		int32_t numIndices;
		int32_t indexOffset;
		int32_t numStrips;
		int32_t stripOffset;
		uint8_t flags;
	};

	struct vtxMesh_t {
		int32_t numStripGroups;
		int32_t stripGroupHeaderOffset;
		uint8_t flags;
	};

	struct vtxModelLOD_t {
		int32_t numMeshes;
		int32_t meshOffset;
		float switchPoint;
	};

	struct vtxModel_t {
		int32_t numLODs;
		int32_t lodOffset;
	};

	struct vtxBodyPart_t {
		int32_t numModels;
		int32_t modelOffset;
	};

	struct vtxHeader_t {
		int32_t version;
		int32_t vertCacheSize;
		uint16_t maxBonesPerStrip;
		uint16_t maxBonesPerTri;
		int32_t maxBonesPerVert;
		int32_t checksum;
		int32_t numLODs;
		int32_t materialReplacementListOffset;
		int32_t numBodyParts;
		int32_t bodyPartOffset;
	};
#pragma pack(pop)
}

namespace impl {
	// a bone as the node it becomes: where it sits in its parent, in the engine's axes and units
	struct MdlBone {
		uf::stl::string name;
		int32_t parent = -1;
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
	};

	// Reads the mesh into `graph` (the bones too, when `bones` is given). The prefix is what the mesh's name starts with (the graph's key, when it has one)
	bool readMdl( pod::Graph& graph, const uf::stl::string& filename, float scale, const uf::stl::string& prefix, uf::stl::vector<impl::MdlBone>* bones ) {
	auto& storage = uf::graph::getStorage( graph );
	uf::stl::vector<impl::Meshlet> meshlets;

	// Read MDL file
	uf::stl::vector<uint8_t> mdlBuffer;
	if ( !uf::io::readAsBuffer(mdlBuffer, filename) ) {
		UF_MSG_ERROR("Failed to find MDL: {}", filename);
		return false;
	}

	const impl::studiohdr_t* mdlHdr = (const impl::studiohdr_t*)mdlBuffer.data();
	if ( mdlHdr->magic != 0x54534449 ) { // "IDST"
		UF_MSG_ERROR("Invalid MDL magic: {}", filename);
		return false;
	}

	// Read metadata
	graph.metadata["valve"]["models"][filename]["mass"] = mdlHdr->mass;

	// read the skeleton: Source is right handed with z up, x forward and y left, and the engine is left handed with y up, z forward and x right.
	// A position goes through the same swizzle the vertices do, and since that swap is a reflection a rotation turns into the one about the mirrored axis: (x, y, z, w) -> (y, -z, -x, w)
	if ( bones ) {
		bones->resize( mdlHdr->numbones );
		for ( int i = 0; i < mdlHdr->numbones; ++i ) {
			const impl::mstudiobone_t& src = *(const impl::mstudiobone_t*)( mdlBuffer.data() + mdlHdr->boneindex + i * sizeof(impl::mstudiobone_t) );
			auto& bone = (*bones)[i];
			bone.name = (const char*)( (const uint8_t*)&src + src.sznameindex );
			bone.parent = src.parent;
			bone.position = impl::convertPos( src.pos, scale );
			bone.orientation = uf::quaternion::normalize( pod::Quaternion<>{ src.quat.y, -src.quat.z, -src.quat.x, src.quat.w } );
		}
	}

	// Read VVD file
	uf::stl::string vvdPath = filename.substr(0, filename.find_last_of('.')) + ".vvd";
	uf::stl::vector<uint8_t> vvdBuffer;
	if ( !uf::io::readAsBuffer(vvdBuffer, vvdPath) ) {
		UF_MSG_ERROR("Failed to find VVD: {}", vvdPath);
		return false;
	}

	const impl::vertexFileHeader_t* vvdHdr = (const impl::vertexFileHeader_t*)vvdBuffer.data();
	if ( vvdHdr->magic != 0x56534449 || vvdHdr->checksum != mdlHdr->checksum ) {
		UF_MSG_ERROR("VVD magic/checksum mismatch for: {}", vvdPath);
		return false;
	}

	// extract material directories (cdtextures)
	uf::stl::vector<uf::stl::string> cdmaterials(mdlHdr->numcdtextures);
	for ( int i = 0; i < mdlHdr->numcdtextures; ++i ) {
		int32_t cdOffset = *(int32_t*)(mdlBuffer.data() + mdlHdr->cdtextureindex + (i * 4));
		uf::stl::string cdPath = (const char*)(mdlBuffer.data() + cdOffset);

		std::replace(cdPath.begin(), cdPath.end(), '\\', '/');
		std::transform(cdPath.begin(), cdPath.end(), cdPath.begin(), ::tolower);
		cdmaterials[i] = cdPath;
	}

	// extract material names from MDL and resolve their full relative paths
	uf::stl::vector<uf::stl::string> materials(mdlHdr->numtextures);
	for ( int i = 0; i < mdlHdr->numtextures; ++i ) {
		int32_t texStructOffset = mdlHdr->textureindex + (i * 64);
		int32_t nameOffset = *(int32_t*)(mdlBuffer.data() + texStructOffset);
		uf::stl::string baseName = (const char*)(mdlBuffer.data() + texStructOffset + nameOffset);
		std::transform(baseName.begin(), baseName.end(), baseName.begin(), ::tolower);

		materials[i] = baseName;

		for ( const auto& cd : cdmaterials ) {
			uf::stl::string attempt = cd + baseName;
			if ( uf::vfs::exists("materials/" + attempt + ".vmt") ) {
				materials[i] = attempt;
				break;
			}
		}
	}

	// extract LOD0 vertices from VVD
	const impl::mstudiovertex_t* vvdVertices = (const impl::mstudiovertex_t*)(vvdBuffer.data() + vvdHdr->vertexDataStart);
	const pod::Vector4f* vvdTangents = nullptr;
	if ( vvdHdr->tangentDataStart != 0 ) vvdTangents = (const pod::Vector4f*)(vvdBuffer.data() + vvdHdr->tangentDataStart);

	uf::stl::vector<impl::mstudiovertex_t> lod0Vertices;
	uf::stl::vector<pod::Vector4f> lod0Tangents;

	if ( vvdHdr->numFixups == 0 ) {
		lod0Vertices.assign(vvdVertices, vvdVertices + vvdHdr->numLODVertexes[0]);
		if (vvdTangents) lod0Tangents.assign(vvdTangents, vvdTangents + vvdHdr->numLODVertexes[0]);

	} else {
		lod0Vertices.resize(vvdHdr->numLODVertexes[0]);
		if (vvdTangents) lod0Tangents.resize(vvdHdr->numLODVertexes[0]);

		const impl::vertexFileFixup_t* fixups = (const impl::vertexFileFixup_t*)(vvdBuffer.data() + vvdHdr->fixupTableStart);
		int targetIndex = 0;
		for ( int i = 0; i < vvdHdr->numFixups; ++i ) {
			if ( fixups[i].lod >= 0 ) {
				uf::stl::memcpy(&lod0Vertices[targetIndex], &vvdVertices[fixups[i].sourceVertexID], fixups[i].numVertexes * sizeof(impl::mstudiovertex_t));
				if ( vvdTangents ) uf::stl::memcpy(&lod0Tangents[targetIndex], &vvdTangents[fixups[i].sourceVertexID], fixups[i].numVertexes * sizeof(pod::Vector4f));
				targetIndex += fixups[i].numVertexes;
			}
		}
	}
	/*
	*/

	// read VTX file
	uf::stl::string vtxPath = filename.substr(0, filename.find_last_of('.')) + ".dx90.vtx";
	uf::stl::vector<uint8_t> vtxBuffer;
	if ( !uf::io::readAsBuffer(vtxBuffer, vtxPath)) return false;

	const impl::vtxHeader_t* vtxHdr = (const impl::vtxHeader_t*)vtxBuffer.data();
	if ( vtxHdr->checksum != mdlHdr->checksum ) {
		UF_MSG_ERROR("VTX checksum mismatch for: {}", vtxPath);
		return false;
	}

	// traverse: BodyPart -> Model -> LOD0 -> Mesh -> StripGroup -> Indices
	const impl::vtxBodyPart_t* bodyParts = (const impl::vtxBodyPart_t*)(vtxBuffer.data() + vtxHdr->bodyPartOffset);
	const impl::mstudiobodyparts_t* mdlBodyParts = (const impl::mstudiobodyparts_t*)((uint8_t*)mdlHdr + mdlHdr->bodypartindex);

	for ( int bp = 0; bp < vtxHdr->numBodyParts; ++bp ) {
		const impl::vtxModel_t* models = (const impl::vtxModel_t*)((uint8_t*)&bodyParts[bp] + bodyParts[bp].modelOffset);
		const impl::mstudiomodel_t* mdlModels = (const impl::mstudiomodel_t*)((uint8_t*)&mdlBodyParts[bp] + mdlBodyParts[bp].modelindex);

		for ( int m = 0; m < bodyParts[bp].numModels; ++m ) {
			const impl::vtxModelLOD_t* lods = (const impl::vtxModelLOD_t*)((uint8_t*)&models[m] + models[m].lodOffset);
			const impl::vtxModelLOD_t& lod0 = lods[0];

			const impl::vtxMesh_t* meshes = (const impl::vtxMesh_t*)((uint8_t*)&lod0 + lod0.meshOffset);
			const impl::mstudiomesh_t* mdlMeshes = (const impl::mstudiomesh_t*)((uint8_t*)&mdlModels[m] + mdlModels[m].meshindex);

			for ( int meshID = 0; meshID < lod0.numMeshes; ++meshID ) {
				const impl::vtxMesh_t& mesh = meshes[meshID];
				const impl::mstudiomesh_t& mdlMesh = mdlMeshes[meshID];

				auto& meshlet = meshlets.emplace_back();
				uf::stl::unordered_map<uint16_t, uint32_t> vertRemap;

				const impl::vtxStripGroup_t* stripGroups = (const impl::vtxStripGroup_t*)((uint8_t*)&mesh + mesh.stripGroupHeaderOffset);
				for ( int sg = 0; sg < mesh.numStripGroups; ++sg ) {
					const impl::vtxStripGroup_t& stripGroup = stripGroups[sg];

					const uint16_t* indices = (const uint16_t*)((uint8_t*)&stripGroup + stripGroup.indexOffset);
					const impl::vtxVertex_t* vtxVerts = (const impl::vtxVertex_t*)((uint8_t*)&stripGroup + stripGroup.vertOffset);

					for ( int i = 0; i < stripGroup.numIndices; i += 3 ) {
						uint32_t tri[3];
						for ( int j = 0; j < 3; ++j ) {
							uint16_t localVertIndex = indices[i + j];
							const impl::vtxVertex_t& vtxVert = vtxVerts[localVertIndex];
							uint16_t originalVvdID = vtxVert.origMeshVertID;

							if ( vertRemap.find(originalVvdID) == vertRemap.end() ) {
								vertRemap[originalVvdID] = meshlet.vertices.size();
								auto& vert = meshlet.vertices.emplace_back();

								const auto& srcVert = lod0Vertices[mdlMesh.vertexoffset + originalVvdID];

								vert.position = impl::convertPos( srcVert.m_vecPosition, scale );
								vert.normal = uf::vector::normalize( impl::convertPos( srcVert.m_vecNormal, 1.0f ) );
								vert.tangent = {0.0f, 0.0f, 0.0f, 1.0f};

								if ( !lod0Tangents.empty() ) {
									auto srcTangent = lod0Tangents[mdlMesh.vertexoffset + originalVvdID];
									pod::Vector3f tangent = uf::vector::normalize( impl::convertPos( srcTangent, 1.0f ) );
									vert.tangent = { tangent.x, tangent.y, tangent.z, srcTangent.w }; // might need to -w
								}

								vert.uv = srcVert.m_vecTexCoord;
								vert.color = { 255, 255, 255, 255 };
								vert.joints.x = srcVert.m_BoneWeights.numbones > 0 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[0]) : 0;
								vert.joints.y = srcVert.m_BoneWeights.numbones > 1 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[1]) : 0;
								vert.joints.z = srcVert.m_BoneWeights.numbones > 2 ? std::max<int8_t>(0, srcVert.m_BoneWeights.bone[2]) : 0;
								vert.joints.w = 0;

								vert.weights.x = srcVert.m_BoneWeights.numbones > 0 ? srcVert.m_BoneWeights.weight[0] : 1.0f;
								vert.weights.y = srcVert.m_BoneWeights.numbones > 1 ? srcVert.m_BoneWeights.weight[1] : 0.0f;
								vert.weights.z = srcVert.m_BoneWeights.numbones > 2 ? srcVert.m_BoneWeights.weight[2] : 0.0f;
								vert.weights.w = 0.0f;

								auto& bounds = meshlet.primitive.instance.bounds;
								if ( vertRemap.size() == 1 ) {
									bounds.min = bounds.max = vert.position;
								} else {
									bounds.min = uf::vector::min( bounds.min, vert.position );
									bounds.max = uf::vector::max( bounds.max, vert.position );
								}
							}

							meshlet.indices.emplace_back(tri[j] = vertRemap[originalVvdID]);
						}
					}
				}

				if ( lod0Tangents.empty() ) uf::mesh::tangents( meshlet.vertices, meshlet.indices );

				size_t materialID = 0;
				uf::stl::string matName = "missing_texture";
				if ( mdlMesh.material < materials.size() ) matName = materials[mdlMesh.material];
				if ( auto it = std::find(graph.materials.begin(), graph.materials.end(), matName); it != graph.materials.end() ) {
					materialID = (int32_t)(std::distance(graph.materials.begin(), it));
				} else {
					int32_t textureID = -1;
					materialID = impl::addMaterial( graph, matName, textureID );
					storage.materials[matName].indexAlbedo = textureID;
				}

				meshlet.primitive.instance.materialID = materialID;

				// recompute bounds
				{
					auto& bounds = meshlet.primitive.instance.bounds;
					bounds.center = ( bounds.max + bounds.min ) * 0.5f;
					bounds.extent = uf::vector::abs( bounds.max - bounds.min ) * 0.5f;
				}
			}
		}
	}

	if ( meshlets.empty() ) {
		UF_MSG_DEBUG_IN(Asset, "Empty mesh={}", filename);
		return false;
	}

	auto meshName = prefix + filename;
	graph.meshes.emplace_back(meshName);
	graph.primitives.emplace_back(meshName);

	auto& mesh = storage.meshes[meshName];
	auto& primitives = storage.primitives[meshName];

	mesh.compile( meshlets, primitives );

	return true;
	}
}

namespace impl {
	// The collision data of a solid in a .phy (the file's own, IVP's: a header, then a tree of convex pieces, each a list of triangles that index its own list of points; in metres, in the space of the
	// bone the solid is on, with IVP's axes) as the points and triangles of its hull, in the engine's units and axes and in the space of that bone (the points go (x, y, z) -> (z, y, x) negated for the
	// engine's x and y: the solid's axes are Source's through (x, z, -y), and the engine's through (-y, z, x)), the triangles turned to face outwards, and the solid's centre of mass
	struct PhyHull {
		uf::stl::vector<pod::Vector3f> points;
		uf::stl::vector<uint32_t> indices;
		pod::Vector3f center = {};
	};
	bool readHull( const uint8_t* data, size_t size, float scale, impl::PhyHull& hull ) {
		auto i32 = [&]( size_t at ) { int32_t v = 0; if ( at + 4 <= size ) std::memcpy( &v, data + at, 4 ); return v; };
		auto f32 = [&]( size_t at ) { float v = 0; if ( at + 4 <= size ) std::memcpy( &v, data + at, 4 ); return v; };
		if ( size < 28 + 48 || std::memcmp( data, "VPHY", 4 ) != 0 ) return false;

		const float toEngine = scale / 0.0254f; // (the file's metres to the scale of the model)
		auto convert = [&]( float x, float y, float z ) { return pod::Vector3f{ -z, -y, x } * toEngine; };

		size_t surface = 28; // (the header: "VPHY", version, type, the surface's size, the drag axis areas and the size of the axis map)
		hull.center = convert( f32( surface + 0 ), f32( surface + 4 ), f32( surface + 8 ) );
		int32_t root = i32( surface + 32 );

		// the tree: a node is 28 bytes (the offset of its right child, the offset of its ledge, which is 0 unless it is a leaf, and a bound) and the left child follows it. A ledge is 16 bytes and
		// then its triangles, 16 each (the first of three edges' point indices at +4, 4 bytes an edge), with its points at the offset it gives
		uf::stl::unordered_map<uint64_t, uint32_t> remap;
		uf::stl::vector<size_t> pending = { surface + (size_t) root };
		size_t guard = 0;
		while ( !pending.empty() && ++guard < 100000 ) {
			size_t node = pending.back(); pending.pop_back();
			if ( node + 28 > size ) return false;
			int32_t right = i32( node ), ledgeOffset = i32( node + 4 );
			if ( ledgeOffset == 0 ) {
				pending.emplace_back( node + (size_t) right );
				pending.emplace_back( node + 28 );
				continue;
			}
			size_t ledge = node + (size_t) ledgeOffset;
			size_t points = ledge + (size_t) i32( ledge );
			int16_t triangles = 0;
			if ( ledge + 16 > size ) return false;
			std::memcpy( &triangles, data + ledge + 12, 2 );
			for ( int t = 0; t < triangles; ++t ) {
				size_t triangle = ledge + 16 + (size_t) t * 16;
				uint32_t corner[3];
				for ( int e = 0; e < 3; ++e ) {
					uint32_t index = (uint32_t) i32( triangle + 4 + e * 4 ) & 0xFFFF;
					uint64_t key = ( (uint64_t) ledge << 16 ) | index;
					auto found = remap.find( key );
					if ( found == remap.end() ) {
						found = remap.emplace( key, (uint32_t) hull.points.size() ).first;
						hull.points.emplace_back( convert( f32( points + index * 16 + 0 ), f32( points + index * 16 + 4 ), f32( points + index * 16 + 8 ) ) );
					}
					corner[e] = found->second;
				}
				if ( corner[0] == corner[1] || corner[1] == corner[2] || corner[0] == corner[2] ) continue;
				hull.indices.insert( hull.indices.end(), { corner[0], corner[1], corner[2] } );
			}
		}
		if ( hull.points.size() < 4 || hull.indices.size() < 12 ) return false;

		// facing outwards: away from the middle of the points (a convex piece is on one side of each of its faces; the file's winding does not survive a change of handedness)
		pod::Vector3f middle = {};
		for ( auto& p : hull.points ) middle += p;
		middle = middle / (float) hull.points.size();
		for ( size_t i = 0; i + 2 < hull.indices.size(); i += 3 ) {
			auto& a = hull.points[hull.indices[i]];
			auto& b = hull.points[hull.indices[i + 1]];
			auto& c = hull.points[hull.indices[i + 2]];
			if ( uf::vector::dot( uf::vector::cross( b - a, c - a ), a - middle ) < 0.0f ) std::swap( hull.indices[i + 1], hull.indices[i + 2] );
		}
		return true;
	}

	// What a model's .phy says about it as a ragdoll, as the description the rigger reads (graph.metadata["ragdoll"]): the solids (a body each, by the name of the bone it is on, with its mass and
	// damping, and the body it hangs from), the limits of the joints between them (degrees: the minimum and maximum about each of the joint's three axes), the pairs of solids that collide with each other
	// (the rest of them, the file means, do not: a forearm against the chest, a foot against the other leg) and the total mass.
	// The file is a header, the collision data of each solid (a convex mesh: not read here) and then text of key-values in blocks.
	bool readPhy( pod::Graph& graph, const uf::stl::string& filename, float scale ) {
		uf::stl::string phyPath = filename.substr( 0, filename.find_last_of('.') ) + ".phy";
		uf::stl::vector<uint8_t> buffer;
		if ( !uf::io::readAsBuffer( buffer, phyPath ) || buffer.size() < 16 ) return false;

		int32_t headerSize = *(const int32_t*)( buffer.data() + 0 );
		int32_t solids = *(const int32_t*)( buffer.data() + 8 );
		size_t offset = headerSize;
		uf::stl::vector<impl::PhyHull> hulls( solids > 0 ? solids : 0 );
		uf::stl::vector<bool> hasHull( hulls.size(), false );
		for ( int32_t i = 0; i < solids; ++i ) {
			if ( offset + 4 > buffer.size() ) return false;
			size_t length = (size_t) *(const int32_t*)( buffer.data() + offset );
			if ( offset + 4 + length > buffer.size() ) return false;
			hasHull[i] = impl::readHull( buffer.data() + offset + 4, length, scale, hulls[i] );
			offset += 4 + length;
		}
		if ( offset >= buffer.size() ) return false;

		uf::stl::string text( (const char*) buffer.data() + offset, buffer.size() - offset );
		uf::stl::vector<ext::json::Value> bodies, constraints;
		uf::stl::vector<std::pair<int32_t, int32_t>> collisions; // the pairs of solids the file lets collide
		bool hasRules = false; // a `collisionrules` block at all (a model without one has every pair collide but the ones that are joined)
		int selfCollisions = -1; // its `selfcollisions` key, when it has one (0: none do, whatever pairs follow)
		uf::stl::vector<uf::stl::string> names; // the name of solid n
		float totalMass = 0.0f;

		uf::stl::string block, key, value;
		ext::json::Value current = ext::json::Value();
		std::istringstream stream( text );
		uf::stl::string line;
		auto flush = [&]() {
			if ( block == "solid" ) {
				names.emplace_back( current["name"].as<uf::stl::string>("") );
				bodies.emplace_back( current );
			} else if ( block == "ragdollconstraint" ) constraints.emplace_back( current );
			block = "";
			current = ext::json::Value();
		};
		while ( std::getline( stream, line ) ) {
			while ( !line.empty() && ( line.back() == '\r' || line.back() == ' ' ) ) line.pop_back();
			if ( line.empty() ) continue;
			if ( line == "}" ) { flush(); continue; }
			if ( line == "{" ) continue;
			if ( line.front() != '"' ) { // a block is its name and then its brace (on the line or the next)
				block = line;
				if ( block.back() == '{' ) block.pop_back();
				while ( !block.empty() && block.back() == ' ' ) block.pop_back();
				if ( block == "collisionrules" ) hasRules = true;
				continue;
			}
			if ( !impl::parseKeyValue( line, key, value ) ) continue;
			if ( block == "editparams" && key == "totalmass" ) totalMass = std::strtof( value.c_str(), NULL );
			if ( block == "collisionrules" && key == "selfcollisions" ) { selfCollisions = std::atoi( value.c_str() ); continue; }
			if ( block == "collisionrules" && key == "collisionpair" ) {
				int a = -1, b = -1;
				if ( std::sscanf( value.c_str(), "%d,%d", &a, &b ) == 2 ) collisions.emplace_back( a, b );
				continue;
			}
			current[key] = impl::processValue( value );
		}

		auto& ragdoll = graph.metadata["ragdoll"]; // (what the entity said about it, a pose, stays)
		ragdoll["mass"] = totalMass;
		ragdoll["bodies"] = ext::json::array();
		ragdoll["constraints"] = ext::json::array();
		for ( size_t solidIndex = 0; solidIndex < bodies.size(); ++solidIndex ) {
			auto& solid = bodies[solidIndex];
			ext::json::Value body = ext::json::Value();
			body["name"] = solid["name"];
			body["parent"] = solid["parent"]; // (the first solid is its own parent)
			body["mass"] = solid["mass"].as<float>( 0.0f );
			body["surfaceprop"] = solid["surfaceprop"];
			body["damping"] = solid["damping"].as<float>( 0.0f );
			body["rotdamping"] = solid["rotdamping"].as<float>( 0.0f );
			if ( solidIndex < hulls.size() && hasHull[solidIndex] ) {
				auto& hull = hulls[solidIndex];
				body["hull"]["center"] = uf::vector::encode( hull.center );
				body["hull"]["points"] = ext::json::array();
				for ( auto& p : hull.points ) { body["hull"]["points"].emplace_back( p.x ); body["hull"]["points"].emplace_back( p.y ); body["hull"]["points"].emplace_back( p.z ); }
				body["hull"]["indices"] = ext::json::array();
				for ( auto i : hull.indices ) body["hull"]["indices"].emplace_back( i );
			}
			ragdoll["bodies"].emplace_back( body );
		}
		for ( auto& src : constraints ) {
			int32_t parent = src["parent"].as<int32_t>( -1 ), child = src["child"].as<int32_t>( -1 );
			if ( parent < 0 || child < 0 || parent >= (int32_t) names.size() || child >= (int32_t) names.size() ) continue;
			ext::json::Value constraint = ext::json::Value();
			constraint["parent"] = names[parent];
			constraint["child"] = names[child];
			constraint["limits"] = ext::json::array();
			for ( auto axis : { "x", "y", "z" } ) {
				constraint["limits"].emplace_back( src[uf::stl::string(axis) + "min"].as<float>( 0.0f ) );
				constraint["limits"].emplace_back( src[uf::stl::string(axis) + "max"].as<float>( 0.0f ) );
			}
			ragdoll["constraints"].emplace_back( constraint );
		}
		// which of the limbs collide with each other. VPhysics: no rules at all, every pair does but the ones that are joined; rules, only the pairs they list (and `selfcollisions 0` lists none)
		if ( !ragdoll["selfCollide"].is<uf::stl::string>() ) ragdoll["selfCollide"] = !hasRules ? "all" : ( selfCollisions == 0 ? "none" : "pairs" ); // (the entity can say, to try the others)
		ragdoll["collide"] = ext::json::array();
		for ( auto& [a, b] : collisions ) {
			if ( a < 0 || b < 0 || a >= (int32_t) names.size() || b >= (int32_t) names.size() ) continue;
			ext::json::Value pair = ext::json::array();
			pair.emplace_back( names[a] );
			pair.emplace_back( names[b] );
			ragdoll["collide"].emplace_back( pair );
		}
		return !bodies.empty();
	}
}

bool ext::valve::loadMdl( pod::Graph& graph, const uf::stl::string& filename ) {
	return impl::readMdl( graph, filename, impl::sourceToMeters, "", NULL );
}

void ext::valve::loadMdl( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata ) {
	uf::graph::preprocess( graph, metadata, filename );
	auto& storage = uf::graph::getStorage( graph );

	uf::stl::string key = graph.metadata["key"].as<uf::stl::string>("");
	if ( key != "" ) key += ":";
	float scale = graph.metadata["valve"]["scale"].as<float>( impl::sourceToMeters ); // (a map's units are 0.07 m, a person's inch is 0.0254 m)

	uf::stl::vector<impl::MdlBone> bones;
	int32_t meshID = (int32_t) graph.meshes.size();
	if ( !impl::readMdl( graph, filename, scale, key, &bones ) ) return;

	// the nodes: the bones, each at its own index (that is what the vertices' joints refer to), then the one that is the model
	const int32_t modelID = (int32_t) bones.size();
	graph.nodes.resize( bones.size() + 1 );
	for ( int32_t i = 0; i < (int32_t) bones.size(); ++i ) {
		auto& node = graph.nodes[i];
		node.name = bones[i].name;
		node.index = i;
		node.parent = bones[i].parent;
		node.transform.position = bones[i].position;
		node.transform.orientation = bones[i].orientation;
		node.transform.scale = { 1, 1, 1 };
		if ( node.parent < 0 ) graph.root.children.emplace_back( i );
		else {
			node.transform.reference = &graph.nodes[node.parent].transform;
			graph.nodes[node.parent].children.emplace_back( i );
		}
	}
	{
		auto& node = graph.nodes[modelID];
		node.name = uf::io::basename( filename );
		node.index = modelID;
		node.parent = -1;
		node.mesh = meshID;
		node.skin = 0;
		graph.root.children.emplace_back( modelID );
	}

	// the skin: every bone is a joint, in the bone's own order. What takes a vertex from the pose the mesh is in to its bone is the inverse of the bone's place in that pose
	{
		auto& name = graph.skins.emplace_back( key + filename + ":skin" );
		auto& skin = storage.skins[name];
		skin.name = filename;
		skin.joints.resize( bones.size() );
		skin.inverseBindMatrices.resize( bones.size() );

		for ( size_t i = 0; i < bones.size(); ++i ) {
			skin.joints[i] = (int32_t) i;
			skin.inverseBindMatrices[i] = uf::matrix::inverse( uf::transform::model( graph.nodes[i].transform ) ); // (the model of a transform is its place in the world: it goes up through its references)
		}
	}

	impl::loadMaterialImages( graph, storage );
	if ( !impl::readPhy( graph, filename, scale ) ) UF_MSG_DEBUG_IN( Asset, "No physics for the model: {}", filename );

	graph.metadata["exporter"]["unwrap"] = false; // (the mesh has its own UVs, and nothing is baked)
	graph.metadata["baking"]["enabled"] = false;
	if ( filename.starts_with("valve://") ) graph.metadata["exporter"]["enabled"] = false;

	uf::graph::postprocess( graph );
}
#endif