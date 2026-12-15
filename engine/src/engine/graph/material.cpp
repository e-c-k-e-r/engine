// a material as an asset of its own (uf/engine/graph/graph.h: readMaterial, writeMaterial), and an image as the Dreamcast reads it
#include <uf/engine/graph/graph.h>
#include <uf/engine/asset/pack.h>
#include <uf/utils/io/file.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/serialize/serializer.h>
#if UF_USE_DC_TEXCONV
	#include <uf/ext/texconv/texconv.h>
#endif

#include <cmath>

namespace {
	struct Slot {
		const char* name;
		int32_t pod::Material::* index;
	};
	const Slot slots[] = {
		{ "albedo", &pod::Material::indexAlbedo },
		{ "normal", &pod::Material::indexNormal },
		{ "emissive", &pod::Material::indexEmissive },
		{ "occlusion", &pod::Material::indexOcclusion },
		{ "metallicRoughness", &pod::Material::indexMetallicRoughness },
		{ "transmission", &pod::Material::indexTransmission },
	};
	bool isImage( const uf::stl::string& path ) {
		const auto extension = uf::string::lowercase( uf::io::extension( path, -1 ) );
		return extension == "png" || extension == "jpg" || extension == "jpeg" || extension == "tga" || extension == "dtex";
	}
}

bool uf::graph::readMaterial( const uf::stl::string& path, pod::Material& material, uf::stl::vector<MaterialSlot>& found ) {
	found.clear();
	// a bare image: white, rough, with it as its albedo
	if ( ::isImage( path ) ) {
		if ( !uf::io::exists( path ) ) return false;
		material = pod::Material{};
		material.colorBase = { 1, 1, 1, 1 };
		material.indexAlbedo = 0;
		found.emplace_back( MaterialSlot{ "albedo", path, "", "", &pod::Material::indexAlbedo } );
		return true;
	}

	uf::stl::vector<uint8_t> bytes;
	if ( !uf::io::exists( path + "/material.bin" ) || !uf::io::readAsBuffer( bytes, path + "/material.bin" ) ) return false;
	const auto materials = uf::graph::unpackMaterials( bytes.data(), bytes.size(), 1 );
	if ( materials.size() != 1 ) return false;
	material = materials.front();

	uf::Serializer manifest;
	if ( uf::io::exists( path + "/pack.json" ) ) manifest.readFromFile( path + "/pack.json" );
	for ( const auto& slot : ::slots ) {
		material.*slot.index = -1;
		MaterialSlot made{ slot.name, path + "/" + slot.name + ".png", "", "", slot.index };
		if ( !uf::io::exists( made.filename ) ) continue;
		const uf::stl::string dtex = path + "/" + slot.name + ".dtex.png";
		if ( uf::io::exists( dtex ) ) {
			made.dtex = dtex;
			made.dtexFormat = manifest["slots"][slot.name]["dtex"].as<uf::stl::string>( "ARGB4444" );
		}
		material.*slot.index = 0; // (which texture of the graph's it is is the reader's to say)
		found.emplace_back( made );
	}
	return true;
}

bool uf::graph::rewriteMaterial( const uf::stl::string& path, const pod::Material& material ) {
	uf::pack::Reader reader;
	if ( !reader.open( path ) ) return false;
	uf::pack::Writer writer;
	pod::Material written = material;
	for ( const auto& slot : ::slots ) written.*slot.index = written.*slot.index >= 0 ? 0 : -1;
	for ( const auto& entry : reader.entries() ) {
		if ( entry.path == "material.bin" && entry.variant.empty() ) continue;
		uf::stl::vector<uint8_t> bytes;
		if ( !reader.read( entry, bytes ) ) return false;
		writer.add( entry.path, bytes, entry.format, entry.compression, entry.variant, entry.flags );
	}
	writer.add( "material.bin", &written, sizeof(written), uf::pack::Format::NATIVE );
	return writer.write( path );
}

bool uf::graph::writeMaterial( const uf::stl::string& path, const pod::Material& material, const uf::stl::vector<std::pair<uf::stl::string, const uf::Image*>>& images ) {
	uf::pack::Writer writer;
	uf::Serializer manifest;
	manifest["root"] = "material.bin";
	manifest["kind"] = "material";

	pod::Material written = material;
	for ( const auto& slot : ::slots ) written.*slot.index = -1;
	for ( const auto& [ name, image ] : images ) {
		if ( !image ) continue;
		const Slot* slot = NULL;
		for ( const auto& s : ::slots ) if ( name == s.name ) slot = &s;
		if ( !slot ) continue;
		uf::stl::vector<uint8_t> png;
		image->save( png );
		if ( png.empty() ) continue;
		written.*slot->index = 0;
		writer.add( name + ".png", png );
		uf::stl::vector<uint8_t> dtex;
		uf::stl::string format;
		if ( uf::graph::dtexOf( *image, name, dtex, format ) ) {
			writer.add( name + ".png", dtex, uf::pack::Format::RAW, uf::pack::Compression::NONE, "dtex" );
			manifest["slots"][name]["dtex"] = format;
		}
	}
	writer.add( "material.bin", &written, sizeof(written), uf::pack::Format::NATIVE );
	const uf::stl::string text = manifest.serialize();
	writer.add( "pack.json", text.data(), text.size(), uf::pack::Format::JSON );
	return writer.write( path );
}

uf::stl::string uf::graph::dtexFormatOf( const uf::Image& image, const uf::stl::string& name ) {
	return name.starts_with( "lightmap" ) || image.getFormat() == uf::renderer::enums::Format::R8G8B8A8_RGBE ? "RGB565" : "ARGB4444";
}

bool uf::graph::dtexOf( const uf::Image& image, const uf::stl::string& name, uf::stl::vector<uint8_t>& out, uf::stl::string& format ) {
#if UF_USE_DC_TEXCONV
	auto img = uf::Image( image );
	pod::Vector2ui size = { 64, 64 };
	uf::stl::string filter = "linear";
	format = uf::graph::dtexFormatOf( image, name );
	if ( format == "RGB565" ) {
		size = { 128, 128 };
		auto* pixels = (pod::Vector4ub*) img.getPixels().data();
		auto& s = img.getDimensions();
		for ( auto p = 0; p < s.x * s.y; ++p ) {
			auto& pixel = pixels[p];
			if ( pixel.w == 0 ) {
				pixel = { 0, 0, 0, 255 };
				continue;
			}
			// decode
			float exp = (float) pixel.w - 128.0f;
			float mult = std::exp2( exp );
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
			pixel = { (uint8_t) ( linear.x ), (uint8_t) ( linear.y ), (uint8_t) ( linear.z ), 255 };
		}
	}
	size = uf::vector::clamp( size, pod::Vector2ui{ 4, 4 }, img.getDimensions() );
	img = img.scale( size, filter );
	auto dtex = ext::texconv::convert( img, format );
	out.clear();
	ext::texconv::save( dtex, out );
	return !out.empty();
#else
	return false;
#endif
}
