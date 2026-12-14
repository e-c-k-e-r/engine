#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/ext/texconv/texconv.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#if !UF_ENV_DREAMCAST
namespace {
	struct EncodingSettings : public ext::json::EncodingSettings {
		bool combined = false;
		bool encodeBuffers = true;
		bool unwrap = true;
		uf::stl::string filename = "";
		uf::stl::string conversion = "";
	};

	
	uf::Serializer encode( const pod::Animation& animation, const EncodingSettings& settings, const pod::Graph& graph, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		uf::Serializer json;
		json["name"] = animation.name;
		json["start"] = animation.start;
		json["end"] = animation.end;

		auto appendToBuffer = [&](const void* data, size_t size) -> size_t {
			size_t offset = outBuffer.size();
			if (size > 0) {
				const uint8_t* bytes = static_cast<const uint8_t*>(data);
				outBuffer.insert(outBuffer.end(), bytes, bytes + size);
			}
			return offset;
		};

		ext::json::reserve( json["samplers"], animation.samplers.size() );
		auto& samplers = json["samplers"];
		for ( auto& sampler : animation.samplers ) {
			auto& sJson = samplers.emplace_back();
			sJson["interpolator"] = sampler.interpolator;

			size_t inputsSize = sampler.inputs.size() * sizeof(float);
			sJson["inputs"]["count"] = sampler.inputs.size();
			sJson["inputs"]["offset"] = appendToBuffer(sampler.inputs.data(), inputsSize);
			sJson["inputs"]["length"] = inputsSize;

			size_t outputsSize = sampler.outputs.size() * sizeof(pod::Vector4f);
			sJson["outputs"]["count"] = sampler.outputs.size();
			sJson["outputs"]["offset"] = appendToBuffer(sampler.outputs.data(), outputsSize);
			sJson["outputs"]["length"] = outputsSize;
		}

		json["buffer"] = binFilename;

		ext::json::reserve( json["channels"], animation.channels.size() );
		auto& channels = json["channels"];
		for ( auto& channel : animation.channels ) {
			auto& cJson = channels.emplace_back();
			cJson["path"] = channel.path;
			cJson["node"] = channel.node;
			cJson["sampler"] = channel.sampler;
		}

		return json;
	}
	uf::Serializer encode( const pod::Skin& skin, const EncodingSettings& settings, const pod::Graph& graph, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename ) {
		uf::Serializer json;
		json["name"] = skin.name;

		ext::json::reserve( json["joints"], skin.joints.size() );
		for ( auto& joint : skin.joints ) {
			json["joints"].emplace_back( joint );
		}

		size_t matricesSize = skin.inverseBindMatrices.size() * sizeof(pod::Matrix4f);
		size_t offset = outBuffer.size();

		if ( matricesSize > 0 ) {
			const uint8_t* bytes = reinterpret_cast<const uint8_t*>(skin.inverseBindMatrices.data());
			outBuffer.insert(outBuffer.end(), bytes, bytes + matricesSize);
		}

		json["inverseBindMatrices"]["buffer"] = binFilename;
		json["inverseBindMatrices"]["count"] = skin.inverseBindMatrices.size();
		json["inverseBindMatrices"]["offset"] = offset;
		json["inverseBindMatrices"]["length"] = matricesSize;

		return json;
	}
	
	uf::Mesh reencode( const uf::Mesh& _mesh, const uf::stl::string& conversion ) {
		uf::Mesh mesh = _mesh.copy();
		if ( conversion != "" ) {
		#if UF_USE_FLOAT16
			if ( conversion == "float16" ) mesh.convert<float, float16>();
			else if ( conversion == "float" ) mesh.convert<float16, float>();
		#endif
		#if UF_USE_BFLOAT16
			if ( conversion == "bfloat16" ) mesh.convert<float, bfloat16>();
			else if ( conversion == "float" ) mesh.convert<bfloat16, float>();
		#endif
			if ( conversion == "uint16_t" ) mesh.convert<float, uint16_t>();
			else if ( conversion == "float" ) mesh.convert<uint16_t, float>();
		}
		mesh.updateDescriptor();
		return mesh;
	}

	uf::Serializer encode( const uf::Mesh& mesh, const EncodingSettings& settings, const pod::Graph& graph, uf::stl::vector<uint8_t>& outBuffer, const uf::stl::string& binFilename, bool checkForConversions = true ) {
		if ( checkForConversions && settings.conversion != "" ) {
		//  return encode( reencode( mesh, settings.conversion ), settings, graph, outBuffer, binFilename, false );
		}

		uf::Serializer json;
		#define SERIALIZE_MESH(N) {\
			auto& input = json["inputs"][#N];\
			input["count"] = mesh.N.count;\
			input["first"] = mesh.N.first;\
			input["size"] = mesh.N.size;\
			input["offset"] = mesh.N.offset;\
			ext::json::reserve( input["attributes"], mesh.N.attributes.size() );\
			for ( auto& attribute : mesh.N.attributes ) {\
				auto& a = input["attributes"].emplace_back();\
				a["descriptor"]["offset"] = attribute.descriptor.offset;\
				a["descriptor"]["size"] = attribute.descriptor.size;\
				a["descriptor"]["format"] = attribute.descriptor.format;\
				a["descriptor"]["name"] = attribute.descriptor.name;\
				a["descriptor"]["type"] = attribute.descriptor.type;\
				a["descriptor"]["components"] = attribute.descriptor.components;\
				a["buffer"] = attribute.buffer;\
				a["offset"] = attribute.offset;\
				a["stride"] = attribute.stride;\
				a["length"] = attribute.length;\
			}\
		}

		SERIALIZE_MESH(vertex);
		SERIALIZE_MESH(index);
		SERIALIZE_MESH(instance);
		SERIALIZE_MESH(indirect);

		ext::json::reserve( json["buffers"], mesh.buffers.size() );
		for ( auto i = 0; i < mesh.buffers.size(); ++i ) {
			size_t offset = outBuffer.size();
			size_t length = mesh.buffers[i].size();

			outBuffer.insert(outBuffer.end(), mesh.buffers[i].begin(), mesh.buffers[i].end());

			auto& bufJson = json["buffers"].emplace_back();
			bufJson["filename"] = binFilename;
			bufJson["offset"] = offset;
			bufJson["length"] = length;
		}

		#undef SERIALIZE_MESH

		return json;
	}
	uf::Serializer encode( const pod::Node& node, const EncodingSettings& settings, const pod::Graph& graph ) {
		uf::Serializer json;
		json["name"] = node.name;
		json["index"] = node.index;
		if ( node.skin >= 0 ) json["skin"] = node.skin;
		if ( node.mesh >= 0 ) json["mesh"] = node.mesh;
		if ( node.parent >= 0 ) json["parent"] = node.parent;
		ext::json::reserve( json["children"], node.children.size() );
		for ( auto& child : node.children ) json["children"].emplace_back(child);

		json["transform"] = uf::transform::encode( node.transform, false, settings );
		json["metadata"] = node.metadata;
		return json;
	}
}
uf::stl::string uf::graph::save( const pod::Graph& graph, const uf::stl::string& filename ) {
	uf::stl::string directory = uf::io::directory( filename ) + "/" + uf::io::basename(filename) + "/";
	uf::stl::string target = uf::io::directory( filename ) + "/" + uf::io::basename(filename) + ".graph";

	uf::Serializer serializer;
	uf::Serializer metadata;

	::EncodingSettings settings = ::EncodingSettings{
		{
			/*.encoding = */graph.metadata["exporter"]["encoding"].as<uf::stl::string>("auto"), // (ext::json::EncodingSettings' order)
			/*.compression = */graph.metadata["exporter"]["compression"].as<uf::stl::string>("auto"),
			/*.pretty = */graph.metadata["exporter"]["pretty"].as<bool>(),
			/*.quantize = */graph.metadata["exporter"]["quantize"].as<bool>(),
			/*.precision = */graph.metadata["exporter"]["precision"].as<uint8_t>(),
		},
		/*.combined = */graph.metadata["exporter"]["combined"].as<bool>(),
		/*.encodeBuffers = */graph.metadata["exporter"]["encode buffers"].as<bool>(true),
		/*.unwrap = */graph.metadata["exporter"]["unwrap"].as<bool>(true),
		/*.filename = */directory + "/graph.json",
		/*.conversion = */graph.metadata["exporter"]["conversion"].as<uf::stl::string>(),
	};

	if ( graph.metadata["exporter"]["compression"].is<bool>() ) {
		settings.compression = graph.metadata["exporter"]["compression"].as<bool>() ? "auto" : "none";
	}
	
	if ( settings.encoding == "auto" ) settings.encoding = ext::json::PREFERRED_ENCODING;
	if ( settings.compression == "auto" ) settings.compression = ext::json::PREFERRED_COMPRESSION;

	if ( !settings.combined ) uf::io::mkdir(directory);
	serializer["metadata"] = graph.metadata;

#if UF_GRAPH_LOAD_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif
	auto& storage = uf::graph::getStorage( graph );

	tasks.queue([&]{
		uf::stl::vector<pod::Material> flatMaterials;
		flatMaterials.reserve(graph.materials.size());
		for ( auto& name : graph.materials ) {
			flatMaterials.emplace_back(storage.materials.map.at(name));
		}

		if (!flatMaterials.empty()) {
			size_t length = flatMaterials.size() * sizeof(pod::Material);
			uf::stl::string binName = "materials.bin";
			uf::io::write(directory + "/" + binName, flatMaterials.data(), length);

			serializer["materials"]["names"] = graph.materials;
			serializer["materials"]["buffer"] = binName;
			serializer["materials"]["count"] = flatMaterials.size();
			serializer["materials"]["length"] = length;
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Texture> flatTextures;
		flatTextures.reserve(graph.textures.size());
		for ( auto& name : graph.textures ) {
			flatTextures.emplace_back(storage.textures.map.at(name));
		}

		if (!flatTextures.empty()) {
			size_t length = flatTextures.size() * sizeof(pod::Texture);
			uf::stl::string binName = "textures.bin";
			uf::io::write(directory + "/" + binName, flatTextures.data(), length);

			serializer["textures"]["names"] = graph.textures;
			serializer["textures"]["buffer"] = binName;
			serializer["textures"]["count"] = flatTextures.size();
			serializer["textures"]["length"] = length;
		}
	});

	tasks.queue([&]{
		if ( graph.samplers.empty() ) return;
		static const char* filters[] = { "nearest", "linear" };
		static const char* addresses[] = { "repeat", "mirrored", "clamp" };
		auto& node = serializer["samplers"];
		node["names"] = graph.samplers;
		ext::json::reserve( node["descriptors"], graph.samplers.size() );
		auto& descriptors = node["descriptors"];
		for ( auto& name : graph.samplers ) {
			auto& sampler = storage.samplers.map.at(name);
			auto& sJson = descriptors.emplace_back();
			sJson["min"] = filters[(size_t) sampler.min];
			sJson["mag"] = filters[(size_t) sampler.mag];
			sJson["u"] = addresses[(size_t) sampler.u];
			sJson["v"] = addresses[(size_t) sampler.v];
			sJson["w"] = addresses[(size_t) sampler.w];
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Light> flatLights;
		uf::stl::vector<uf::stl::string> lightNames;
		flatLights.reserve(graph.lights.size());
		lightNames.reserve(graph.lights.size());

		for ( auto& pair : graph.lights ) {
			lightNames.emplace_back(pair.first);
			flatLights.emplace_back(pair.second);
		}

		if (!flatLights.empty()) {
			size_t length = flatLights.size() * sizeof(pod::Light);
			uf::stl::string binName = "lights.bin";
			uf::io::write(directory + "/" + binName, flatLights.data(), length);

			serializer["lights"]["names"] = lightNames;
			serializer["lights"]["buffer"] = binName;
			serializer["lights"]["count"] = flatLights.size();
			serializer["lights"]["length"] = length;
		}
	});

	// what is known of the light about places, for what moves
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		if ( uf::graph::packAmbientProbes( storage.ambientProbes, blob, graph.token ) ) {
			uf::stl::string binName = "ambientprobes.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			serializer["ambientProbes"]["buffer"] = binName;
			serializer["ambientProbes"]["length"] = blob.size();
		}
	});

	// the lights that make the lightmaps change (Source styles, Dark animated lights), else a loaded graph has nothing to switch
	tasks.queue([&]{
		uf::stl::vector<uint8_t> blob;
		ext::json::Value json;
		if ( uf::lightmap::pack( storage.lightLayers, graph.images, json, blob ) ) {
			uf::stl::string binName = "lightlayers.bin";
			uf::io::write(directory + "/" + binName, blob.data(), blob.size());
			json["buffer"] = binName;
			json["length"] = blob.size();
			serializer["lightLayers"] = json;
		}
	});

	tasks.queue([&]{
		uf::stl::vector<pod::Primitive> flatPrimitives;
		size_t totalPrimitives = 0;
		for ( auto& name : graph.primitives ) {
			totalPrimitives += storage.primitives.map.at(name).size();
		}
		flatPrimitives.reserve(totalPrimitives);

		ext::json::reserve( serializer["primitives"], graph.primitives.size() );

		for ( size_t i = 0; i < graph.primitives.size(); ++i ) {
			auto& name = graph.primitives[i];
			auto& primArray = storage.primitives.map.at(name);

			size_t byteOffset = flatPrimitives.size() * sizeof(pod::Primitive);
			size_t byteLength = primArray.size() * sizeof(pod::Primitive);

			flatPrimitives.insert(flatPrimitives.end(), primArray.begin(), primArray.end());

			auto& json = serializer["primitives"].emplace_back();
			json["name"] = name;
			json["count"] = primArray.size();
			json["offset"] = byteOffset;
			json["length"] = byteLength;
		}

		if ( !flatPrimitives.empty() ) {
			uf::stl::string binName = "primitives.bin";
			uf::io::write(directory + "/" + binName, flatPrimitives.data(), flatPrimitives.size() * sizeof(pod::Primitive));
			serializer["metadata"]["buffers"]["primitives"] = binName;
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["meshes"], graph.meshes.size() );

		uf::stl::vector<uint8_t> meshesBuffer;
		uf::stl::vector<uint8_t> minBuffer;
		
		uf::stl::string binName = "meshes." + (settings.compression == "none" ? "bin" : settings.compression);
		uf::stl::string minBinName = "meshes.min." + (settings.compression == "none" ? "bin" : settings.compression);

		for ( auto& name : graph.meshes ) {
			auto& mesh = storage.meshes.map.at(name);

			auto json = encode(mesh, settings, graph, meshesBuffer, binName);
			json["name"] = name;

			// to-do: properly flag this
			if ( true ) {
				uf::Mesh minMesh = mesh.copy();
				minMesh.prune( { "position", "uv", "st", "joints", "weights" } ); // (a skin's too: what draws it is made of them)
				minMesh.convert<float, uint16_t>();
				minMesh.interleave();

				json["min"] = encode( minMesh, settings, graph, minBuffer, minBinName );
			}

			serializer["meshes"].emplace_back(json);
		}

		if ( !meshesBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, meshesBuffer);
		}
		if ( !minBuffer.empty() ) {
			uf::io::write(directory + "/" + minBinName, minBuffer);
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["bvhs"], graph.meshes.size() );

		uf::stl::vector<uint8_t> buffer;
		uf::stl::string binName = "bvhs." + (settings.compression == "none" ? "bin" : settings.compression);

		auto offset = 0;
		for ( auto& name : graph.meshes ) {
			auto& mesh = storage.meshes.map.at(name);
			pod::BVH bvh;
			uf::bvh::build( bvh, mesh );

			auto length = uf::bvh::serialize( bvh, buffer, offset );

			uf::Serializer json;
			json["name"] = name;
			json["filename"] = binName;
			json["offset"] = offset;
			json["length"] = length;
			serializer["bvhs"].emplace_back(json);

			offset += length;
		}

		if ( !buffer.empty() ) {
			uf::io::write(directory + "/" + binName, buffer);
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["animations"], graph.animations.size() );

		uf::stl::vector<uint8_t> animsBuffer;
		uf::stl::string binName = "animations.bin";

		// (saved by their own names: what reads it puts its key before them, as uf::graph::animate looks for them)
		uf::stl::string prefix = graph.metadata.contains( "key" ) ? graph.metadata["key"].as<uf::stl::string>( "" ) : ""; // (const: [] on a missing key asserts)
		if ( !prefix.empty() ) prefix += ":";
		for ( auto& name : graph.animations ) {
			auto& animation = storage.animations.map.at(name);
			serializer["animations"][!prefix.empty() && name.starts_with( prefix ) ? name.substr( prefix.size() ) : name] = encode(animation, settings, graph, animsBuffer, binName);
		}

		if ( !animsBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, animsBuffer);
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["skins"], graph.skins.size() );

		uf::stl::vector<uint8_t> skinsBuffer;
		uf::stl::string binName = "skins.bin";

		for ( auto& name : graph.skins ) {
			auto& skin = storage.skins.map.at(name);
			serializer["skins"].emplace_back( encode(skin, settings, graph, skinsBuffer, binName) );
		}

		if ( !skinsBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, skinsBuffer);
		}
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["images"], graph.images.size() );

		uf::stl::vector<uint8_t> imagesBuffer;
		uf::stl::vector<uint8_t> dtexBuffer;
		uf::stl::string binName = "images.bin";
		uf::stl::string dtexBinName = "images.dtex.bin";

		for ( size_t i = 0; i < graph.images.size(); ++i ) {
			auto& name = graph.images[i];
			auto& image = storage.images.map.at(name).data;
			uf::Serializer json;
			json["name"] = name;
			json["format"] = image.getFormat();

			if ( !settings.combined ) {
				uf::stl::string f = FMT_FORMAT("image.{}.png", i );
				image.save(FMT_FORMAT("{}/{}", directory, f));
				json["filename"] = f;
			} else {
				uf::stl::vector<uint8_t> pngBytes;
				image.save( pngBytes );

				size_t offset = imagesBuffer.size();
				size_t length = pngBytes.size();
				imagesBuffer.insert(imagesBuffer.end(), pngBytes.begin(), pngBytes.end());

				json["filename"] = binName;
				json["offset"] = offset;
				json["length"] = length;
			}
			json["layers"] = image.layers;

		#if UF_USE_DC_TEXCONV
			auto img = uf::Image(image);
			pod::Vector2ui size = { 64, 64 };
			uf::stl::string filter = "linear"; // "nearest"
			uf::stl::string dtexFormat = "ARGB4444";
			if ( name.starts_with("lightmap") || img.getFormat() == uf::renderer::enums::Format::R8G8B8A8_RGBE ) {
				size = { 128, 128 };
				filter = "linear";
				dtexFormat = "RGB565";
				auto* pixels = (pod::Vector4ub*) img.getPixels().data();
				auto& s = img.getDimensions();
				for ( auto p = 0; p < s.x * s.y; ++p ) {
					auto& pixel = pixels[p];
					if ( pixel.w == 0 ) {
						pixel = {0,0,0,255};
						continue;
					}

					// decode
					float exp = (float) pixel.w - 128.0f;
					float mult = std::exp2(exp);

					const float gamma = 1.0f / 2.2f;
					auto linear = pod::Vector3f{ pixel.x, pixel.y, pixel.z } * mult / 255.0f;
					// tone-map
					FOR_EACH( 3, {
						linear[i] = linear[i] / ( 1 + linear[i] );
					});
					// gamma correct
					linear = uf::vector::pow( uf::vector::clamp( linear, 0.0f, 1.0f ), gamma );
					// 0-1 => 0-255
					linear *= 255.0f;
					pixel = { (uint8_t)(linear.x), (uint8_t)(linear.y), (uint8_t)(linear.z), 255 };
				}
			}
			size = uf::vector::clamp( size, pod::Vector2ui{ 4, 4 }, img.getDimensions() );

			img = img.scale( size, filter );
			uf::stl::vector<uint8_t> dtexBytes;
			auto dtex = ext::texconv::convert( img, dtexFormat );
			ext::texconv::save( dtex, dtexBytes );

			size_t dtexOffset = dtexBuffer.size();
			size_t dtexLength = dtexBytes.size();
			dtexBuffer.insert(dtexBuffer.end(), dtexBytes.begin(), dtexBytes.end());

			json["dtex"]["filename"] = dtexBinName;
			json["dtex"]["offset"] = dtexOffset;
			json["dtex"]["length"] = dtexLength;
			json["dtex"]["format"] = dtexFormat;
		#endif

			serializer["images"].emplace_back( json );
		}

		if ( settings.combined && !imagesBuffer.empty() ) {
			uf::io::write(directory + "/" + binName, imagesBuffer);
		}

	#if UF_USE_DC_TEXCONV
		if ( !dtexBuffer.empty() ) {
			uf::io::write(directory + "/" + dtexBinName, dtexBuffer);
		}
	#endif
	});

	tasks.queue([&]{
		ext::json::reserve( serializer["nodes"], graph.nodes.size() );
		for ( auto& node : graph.nodes ) serializer["nodes"].emplace_back( encode(node, settings, graph) );
		serializer["root"] = encode(graph.root, settings, graph);
	});

	uf::thread::execute( tasks );

	if ( !settings.combined ) target = directory + "/graph.json";
	serializer.writeToFile( target );
	UF_MSG_DEBUG_IN(Graph, "Saved graph to {}", target);

/*
	if ( graph.metadata["exporter"]["quit"].as<bool>(true) ) {
		ext::json::Value payload;
		payload["message"] = "Termination after gltf conversion requested.";
		uf::scene::getCurrentScene().queueHook("system:Quit", payload);
	}
*/

	return target;
}

uf::stl::string uf::graph::print( const pod::Graph& graph ) {
	uf::stl::stringstream ss;
#if 1
	ss << "Graph Data:"
		"\n\tImages: " << graph.images.size() << ""
		"\n\tTextures: " << graph.textures.size() << ""
		"\n\tMaterials: " << graph.materials.size() << ""
		"\n\tLights: " << graph.lights.size() << ""
		"\n\tMeshes: " << graph.meshes.size() << ""
		"\n\tAnimations: " << graph.animations.size() << ""
		"\n\tNodes: " << graph.nodes.size() << ""
		"\n";
	ss << "Graph Tree: \n";
	std::function<void(const pod::Node&, size_t)> print = [&]( const pod::Node& node, size_t indent ) {
		for ( size_t i = 0; i < indent; ++i ) ss << "\t";
		ss << "Node[" << node.index << "] " << node.name << ":\n";
		for ( auto index : node.children ) print( graph.nodes[index], indent + 1 );
	};
	print( graph.root, 1 );
#endif
	return ss.str();
}
uf::Serializer uf::graph::stats( const pod::Graph& graph ) {
	ext::json::Value json;
	return json;
}
#endif