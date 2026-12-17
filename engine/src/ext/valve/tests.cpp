// a game model as a graph (`test Mdl`); needs HL2 files from the config's VPKs, otherwise does nothing
#if UF_USE_VALVE
#include <uf/ext/valve/mdl.h>
#include <uf/ext/valve/common.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/ext/valve/keyvalues.h>
#include <uf/ext/valve/vtf.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/math/physics/impl.h>
#include <cfloat>
#include <uf/utils/tests/tests.h>

namespace {
	const uf::stl::string citizen = "valve://models/humans/group01/male_02.mdl";
	bool available() { return uf::vfs::exists( citizen ) && uf::vfs::exists( "valve://models/humans/group01/male_02.phy" ); }

	struct Model {
		pod::Graph graph;
		Model( const char* animation = NULL, const uf::stl::string& path = citizen ) {
			uf::Serializer metadata;
			if ( animation ) metadata["valve"]["animations"] = ext::json::array();
			if ( animation ) metadata["valve"]["animations"].emplace_back( animation );
			metadata["exporter"]["enabled"] = false;
			ext::valve::loadMdl( graph, path, metadata );
		}
		~Model() { if ( graph.storage ) delete graph.storage; }
		pod::Graph::Storage& storage() { return uf::graph::getStorage( graph ); }
	};
}

TEST(Mdl_ASkeletonIsNodesAndASkinWhoseInverseBindMatricesUndoTheirNodes, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.graph;
	EXPECT_TRUE( graph.nodes.size() == 57 ); // 56 bones, and the model
	EXPECT_TRUE( graph.skins.size() == 1 );
	auto& skin = model.storage().skins[graph.skins[0]];
	EXPECT_TRUE( skin.joints.size() == 56 );
	EXPECT_TRUE( skin.inverseBindMatrices.size() == 56 );
	EXPECT_TRUE( graph.nodes[56].skin == 0 && graph.nodes[56].mesh == 0 );

	float worst = 0.0f;
	for ( size_t i = 0; i < 56; ++i ) {
		EXPECT_TRUE( skin.joints[i] == (int32_t) i );
		EXPECT_TRUE( graph.nodes[i].parent < (int32_t) i ); // a bone comes after the one it hangs from
		auto product = skin.inverseBindMatrices[i] * uf::transform::model( graph.nodes[i].transform );
		auto identity = uf::matrix::identity();
		for ( size_t k = 0; k < 16; ++k ) worst = std::max( worst, std::abs( product[k] - identity[k] ) );
	}
	EXPECT_TRUE( worst < 1.0e-4f );

	// the pelvis is where the file says: 38.57 inches up
	auto pelvis = uf::transform::flatten( graph.nodes[0].transform );
	EXPECT_NEAR( pelvis.position.y, 38.57f * 0.0254f, 0.01f );
})

TEST(Mdl_TheVerticesAreBoneRelativeAndNearTheirBones, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.graph;
	auto& skin = model.storage().skins[graph.skins[0]];
	auto& mesh = model.storage().meshes[graph.meshes[0]];

	size_t vertices = 0, distant = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			auto local = uf::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++vertices;
			if ( uf::vector::norm( local ) > 0.6f ) ++distant;
		}
	}
	EXPECT_TRUE( vertices > 1000 );
	EXPECT_TRUE( distant == 0 );
})

TEST(Mdl_ThePhysicsOfAModelIsTheDescriptionOfItsRagdoll, {
	if ( !available() ) return;
	Model model;
	auto& description = model.graph.metadata["ragdoll"];
	EXPECT_TRUE( description["bodies"].size() == 15 );
	EXPECT_TRUE( description["constraints"].size() == 14 );
	EXPECT_TRUE( description["collide"].size() == 13 );
	EXPECT_NEAR( description["mass"].as<float>(), 90.0f, 0.01f );
	EXPECT_TRUE( description["selfCollide"].as<uf::stl::string>() == "pairs" );
	EXPECT_TRUE( description["bodies"][0]["surfaceprop"].as<uf::stl::string>() == "flesh" );

	float mass = 0.0f;
	bool pelvis = false;
	for ( size_t i = 0; i < description["bodies"].size(); ++i ) {
		auto& body = description["bodies"][i];
		mass += body["mass"].as<float>();
		pelvis = pelvis || body["name"].as<uf::stl::string>() == "ValveBiped.Bip01_Pelvis";
	}
	EXPECT_NEAR( mass, 90.0f, 0.5f );
	EXPECT_TRUE( pelvis );

	// a knee bends one way, limits per axis in degrees: [0, 0], [0, 0], [-12, 126]
	for ( size_t i = 0; i < description["constraints"].size(); ++i ) {
		auto& constraint = description["constraints"][i];
		if ( constraint["child"].as<uf::stl::string>() != "ValveBiped.Bip01_R_Calf" ) continue;
		auto& limits = constraint["limits"];
		EXPECT_TRUE( limits.size() == 6 );
		EXPECT_NEAR( limits[4].as<float>(), -12.0f, 0.01f );
		EXPECT_NEAR( limits[5].as<float>(), 126.0f, 0.01f );
	}
})

TEST(Mdl_TheHullOfASolidIsWhereTheSkinOfItsBoneIs, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.graph;
	auto& skin = model.storage().skins[graph.skins[0]];
	auto& mesh = model.storage().meshes[graph.meshes[0]];
	auto& description = model.graph.metadata["ragdoll"];

	// the mean of the vertices a bone moves the most, in the space of that bone, for each bone
	uf::stl::vector<pod::Vector3f> sum( skin.joints.size(), pod::Vector3f{} );
	uf::stl::vector<size_t> count( skin.joints.size(), 0 );
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			sum[joints[best]] += uf::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++count[joints[best]];
		}
	}

	size_t checked = 0;
	for ( size_t b = 0; b < description["bodies"].size(); ++b ) {
		auto& body = description["bodies"][b];
		if ( !ext::json::isObject( body["hull"] ) ) continue;
		size_t joint = skin.joints.size();
		for ( size_t j = 0; j < skin.joints.size(); ++j ) if ( graph.nodes[skin.joints[j]].name == body["name"].as<uf::stl::string>() ) joint = j;
		EXPECT_TRUE( joint < skin.joints.size() && count[joint] > 0 );
		if ( joint >= skin.joints.size() || count[joint] == 0 ) continue;

		pod::Vector3f mean = sum[joint] / (float) count[joint];
		pod::Vector3f lo = { FLT_MAX, FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		auto& points = body["hull"]["points"];
		for ( size_t i = 0; i + 2 < points.size(); i += 3 ) {
			pod::Vector3f p = { points[i].as<float>(), points[i + 1].as<float>(), points[i + 2].as<float>() };
			lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
		}
		const float slack = 0.06f;
		EXPECT_TRUE( mean.x > lo.x - slack && mean.x < hi.x + slack && mean.y > lo.y - slack && mean.y < hi.y + slack && mean.z > lo.z - slack && mean.z < hi.z + slack );
		++checked;
	}
	EXPECT_TRUE( checked == 15 );
})

TEST(Mdl_ASequenceInTheModelItselfIsReadToo, {
	if ( !available() ) return;
	Model model( "ragdoll" );
	auto& graph = model.graph;
	EXPECT_TRUE( graph.animations.size() == 1 );
	if ( graph.animations.size() != 1 ) return;
	auto& animation = model.storage().animations[graph.animations[0]];
	EXPECT_NEAR( animation.end, 100.0f / 30.0f, 1.0e-3f ); // 101 frames
	bool found = false;
	for ( auto& channel : animation.channels ) {
		if ( channel.node != 0 || channel.path != "translation" ) continue;
		found = true;
		EXPECT_NEAR( animation.samplers[channel.sampler].outputs[0].y, 38.5669f * 0.0254f, 0.005f );
	}
	EXPECT_TRUE( found );
})

TEST(Mdl_ASequenceOfTheModelIsAnAnimationOfItsGraph, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& graph = model.graph;
	EXPECT_TRUE( graph.animations.size() == 1 );
	if ( graph.animations.size() != 1 ) return;
	auto& animation = model.storage().animations[graph.animations[0]];
	EXPECT_TRUE( animation.name == "idle_subtle" );
	EXPECT_TRUE( animation.channels.size() == 112 );
	EXPECT_NEAR( animation.end, 279.0f / 30.0f, 1.0e-3f ); // 280 frames

	// first track is the pelvis position: 38.14 inches up in frame 0
	for ( auto& channel : animation.channels ) {
		auto& sampler = animation.samplers[channel.sampler];
		EXPECT_TRUE( sampler.inputs.size() == 280 && sampler.outputs.size() == 280 );
		if ( channel.path == "rotation" ) {
			float worst = 0.0f;
			for ( auto& q : sampler.outputs ) worst = std::max( worst, std::abs( uf::vector::norm( q ) - 1.0f ) );
			EXPECT_TRUE( worst < 1.0e-3f ); // turns: unit quaternions
		}
		if ( channel.node == 0 && channel.path == "translation" ) EXPECT_NEAR( sampler.outputs[0].y, 38.14f * 0.0254f, 0.01f );
	}
})

TEST(Mdl_AMaterialIsOpaqueUnlessItSaysItIsNot, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.graph;
	const char* names[] = { "models/props_vehicles/car005a_01", "effects/fogcards/fogcard_01a", "models/pigeon/pigeon_sheet", "glass/glasswindow007a" };
	for ( auto name : names ) impl::addMaterial( graph, name );
	impl::loadMaterialImages( graph, model.storage() );
	auto& materials = model.storage().materials;
	EXPECT_TRUE( materials["models/props_vehicles/car005a_01"].modeAlpha == pod::Material::AlphaMode::OPAQUE );
	EXPECT_TRUE( materials["glass/glasswindow007a"].modeAlpha == pod::Material::AlphaMode::BLEND );
	// `$additive` over `$translucent`, tinted by its `$color` ([.60 .45 .32])
	const auto& fogcard = materials["effects/fogcards/fogcard_01a"];
	EXPECT_TRUE( fogcard.modeAlpha == pod::Material::AlphaMode::ADDITIVE );
	EXPECT_NEAR( fogcard.colorBase[0], 0.60f, 1.0e-4f ); EXPECT_NEAR( fogcard.colorBase[2], 0.32f, 1.0e-4f );
	EXPECT_TRUE( materials["models/pigeon/pigeon_sheet"].modeAlpha == pod::Material::AlphaMode::MASK ); // `"$alphatest" 1`, a value with no quotes
})

namespace {
	using ext::valve::KeyValues;
	bool read( KeyValues& kv, const uf::stl::string& text, ext::valve::KeyValuesOptions options = ext::valve::KeyValuesOptions{} ) { return ext::valve::parseKeyValues( kv, text, options ); }
	bool has( const KeyValues& block, const uf::stl::string& key ) { return block.find( key ) != NULL; }
}

TEST(KeyValues_AStringIsQuotedOrNotAndABlockIsInBraces, {
	KeyValues kv;
	bool whole = read( kv, R"vmt(
"LightmappedGeneric"
{
	"$basetexture" "brick/wall" // a comment
	"$alphatest" 1
	$translucent 0
	"$color" "[1 1 1]"
	"$tint" [0 0.5 1]
	// "$nothing" "here"
	"Proxies"
	{
		"Sine" { "resultVar" "$alpha" }
	}
}
)vmt" );
	EXPECT_TRUE( whole );
	EXPECT_TRUE( kv.block );
	EXPECT_EQ( kv.children.size(), (size_t) 1 );
	auto& shader = kv.children[0];
	EXPECT_TRUE( shader.block && shader.key == "LightmappedGeneric" );
	EXPECT_EQ( shader.children.size(), (size_t) 6 );
	EXPECT_TRUE( shader.get( "$basetexture" ) == "brick/wall" );
	EXPECT_TRUE( shader.get( "$alphatest" ) == "1" );
	EXPECT_TRUE( shader.get( "$ALPHATEST" ) == "1" ); // keys are of any case
	EXPECT_TRUE( shader.get( "$translucent" ) == "0" );
	EXPECT_TRUE( shader.get( "$color" ) == "[1 1 1]" );
	EXPECT_TRUE( shader.get( "$tint" ) == "[0 0.5 1]" );
	EXPECT_FALSE( has( shader, "$nothing" ) );
	EXPECT_TRUE( shader.get( "$nothing", "none" ) == "none" );
	auto* sine = shader.find( "proxies" ) ? shader.find( "proxies" )->find( "sine" ) : NULL;
	EXPECT_TRUE( sine != NULL );
	if ( sine ) EXPECT_TRUE( sine->get( "resultvar" ) == "$alpha" );
})

TEST(KeyValues_ACommentIsNotInAStringAndAStringCanGoOverLines, {
	KeyValues kv;
	EXPECT_TRUE( read( kv, "\"a\" \"http://x//y\" // trailing\n\"b\" \"two\nlines\"\n\"c\" \"3\"//with no space\n\"d\" \"4\"\r\n" ) );
	EXPECT_EQ( kv.children.size(), (size_t) 4 );
	EXPECT_TRUE( kv.get( "a" ) == "http://x//y" );
	EXPECT_TRUE( kv.get( "b" ).find( "two" ) == 0 && kv.get( "b" ).find( "lines" ) != uf::stl::string::npos );
	EXPECT_TRUE( kv.get( "c" ) == "3" );
	EXPECT_TRUE( kv.get( "d" ) == "4" );
})

TEST(KeyValues_AConditionLeavesAnEntryOutWhenItIsFalse, {
	const char* text = R"kv(
"a" "1" [$WIN32]
"b" "2" [$X360]
"c" [!$X360] "3"
"d" "4" [$X360 || $WIN32]
"e" "5" [$WIN32 && $X360]
"f" "6" [!$WIN32 || $X360]
"blk" { "x" "1" } [$X360]
"blk2" [$WIN32] { "y" "1" }
"g" "7"
)kv";
	KeyValues pc;
	EXPECT_TRUE( read( pc, text ) );
	EXPECT_EQ( pc.children.size(), (size_t) 5 );
	for ( auto key : { "a", "c", "d", "blk2", "g" } ) EXPECT_TRUE( has( pc, key ) );
	for ( auto key : { "b", "e", "f", "blk" } ) EXPECT_FALSE( has( pc, key ) );
	EXPECT_TRUE( pc.get( "c" ) == "3" );
	EXPECT_TRUE( pc.find( "blk2" )->block && pc.find( "blk2" )->get( "y" ) == "1" );

	ext::valve::KeyValuesOptions console; console.defines = { "X360" };
	KeyValues x360;
	EXPECT_TRUE( read( x360, text, console ) );
	for ( auto key : { "b", "d", "f", "blk", "g" } ) EXPECT_TRUE( has( x360, key ) );
	for ( auto key : { "a", "c", "e", "blk2" } ) EXPECT_FALSE( has( x360, key ) );
})

// entity lump: keyless blocks, repeating keys (outputs) in order, values with braces
TEST(KeyValues_AnEntityLumpIsABlockOfPairsEachAndTheirOutputsRepeat, {
	KeyValues kv;
	EXPECT_TRUE( read( kv, R"kv(
{
"classname" "worldspawn"
"skyname" "sky_day01_01"
}
{
"classname" "func_button"
"OnPressed" "door,Open,,0,-1"
"OnPressed" "light,TurnOn,,0.5,-1"
"message" "{not a brace}"
"model" "*12"
}
)kv" ) );
	EXPECT_EQ( kv.children.size(), (size_t) 2 );
	EXPECT_TRUE( kv.children[0].block && kv.children[0].key.empty() );
	EXPECT_TRUE( kv.children[0].get( "classname" ) == "worldspawn" );
	auto& button = kv.children[1];
	EXPECT_EQ( button.children.size(), (size_t) 5 );
	EXPECT_TRUE( button.get( "message" ) == "{not a brace}" );
	EXPECT_TRUE( button.get( "OnPressed" ) == "light,TurnOn,,0.5,-1" ); // the last
	EXPECT_TRUE( button.find( "OnPressed" )->value == "door,Open,,0,-1" ); // the first
	EXPECT_TRUE( button.children[1].key == "OnPressed" && button.children[2].key == "OnPressed" ); // and in the order they are in
})

TEST(KeyValues_AFileThatIsNotWholeIsReadAsFarAsItGoes, {
	KeyValues kv;
	EXPECT_FALSE( read( kv, "\"a\" { \"b\" \"c\"" ) ); // never closed
	EXPECT_TRUE( kv.children.size() == 1 && kv.children[0].block && kv.children[0].get( "b" ) == "c" );

	EXPECT_FALSE( read( kv, "\"a\" \"1\" } \"b\" \"2\"" ) ); // a brace that closes nothing
	EXPECT_TRUE( kv.get( "a" ) == "1" && kv.get( "b" ) == "2" );

	EXPECT_FALSE( read( kv, "\"a\" \"1\" \"b\"" ) ); // a key with nothing
	EXPECT_TRUE( kv.get( "a" ) == "1" );
	EXPECT_FALSE( read( kv, "\"a\" \"1\" \"b\" }" ) ); // nor is it the brace of what is not open

	EXPECT_FALSE( read( kv, "\"a\" \"1" ) ); // a quote never closed

	const char text[] = "\"a\" \"1\"\0\"b\" \"2\"";
	EXPECT_TRUE( read( kv, uf::stl::string( text, sizeof(text) - 1 ) ) );
	EXPECT_EQ( kv.children.size(), (size_t) 1 );
})

TEST(KeyValues_ABackslashIsAnEscapeOnlyWhenTheFileSaysItIs, {
	const char* text = R"kv("a" "x\\y" "b" "t\tb" "c" "say \"hi\"")kv";
	KeyValues kv;
	EXPECT_TRUE( read( kv, "\"a\" \"x\\\\y\" \"b\" \"models\\props\"" ) ); // a path: left as it is
	EXPECT_TRUE( kv.get( "a" ) == "x\\\\y" && kv.get( "b" ) == "models\\props" );

	ext::valve::KeyValuesOptions steam; steam.escapes = true;
	EXPECT_TRUE( read( kv, text, steam ) );
	EXPECT_TRUE( kv.get( "a" ) == "x\\y" );
	EXPECT_TRUE( kv.get( "b" ) == "t\tb" );
	EXPECT_TRUE( kv.get( "c" ) == "say \"hi\"" );
})

TEST(KeyValues_ASteamLibraryFoldersFileHasItsPathsInItsNumberedBlocks, {
	ext::valve::KeyValuesOptions steam; steam.escapes = true;
	KeyValues kv;
	EXPECT_TRUE( read( kv, R"kv(
"libraryfolders"
{
	"0"
	{
		"path"		"C:\\Program Files (x86)\\Steam"
		"label"		""
		"apps"
		{
			"228980"		"1048576"
		}
	}
	"1"
	{
		"path"		"D:\\Games\\SteamLibrary"
	}
}
)kv", steam ) );
	auto* folders = kv.find( "LibraryFolders" );
	EXPECT_TRUE( folders != NULL );
	if ( folders ) {
		EXPECT_EQ( folders->children.size(), (size_t) 2 );
		EXPECT_TRUE( folders->children[0].get( "path" ) == "C:\\Program Files (x86)\\Steam" );
		EXPECT_TRUE( folders->children[1].get( "path" ) == "D:\\Games\\SteamLibrary" );
		EXPECT_TRUE( folders->children[0].find( "apps" )->block );
	}
})

// a VMT is a shader and a block of parameters, patches include a VMT with `insert` and `replace`
TEST(Vmt_AMaterialIsItsParametersOfTheLevelThePcHas, {
	uf::Serializer vmt;
	EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt(
"LightmappedGeneric"
{
	"$basetexture" "Brick\Wall"
	"$alphatest" 1
	"$color" "[1 1 1]"
	">=DX90" { "$bumpmap" "brick/wall_normal" }
	"<DX90" { "$bumpmap" "brick/wall_flat" "$fallback" "yes" }
	"LightmappedGeneric_DX9" { "$envmap" "env_cubemap" }
	"LightmappedGeneric_DX8" { "$envmap" "env_cubemap_dx8" "$dx8only" 1 }
	"Proxies" { "Sine" { "resultVar" "$alpha" "sinePeriod" "2" } }
}
)vmt" ) );
	EXPECT_TRUE( vmt["shader"].as<uf::stl::string>("") == "lightmappedgeneric" );
	EXPECT_TRUE( vmt["$basetexture"].as<uf::stl::string>("") == "brick/wall" ); // lower case, the separators of a path /
	EXPECT_EQ( vmt["$alphatest"].as<int>(0), 1 );
	EXPECT_TRUE( vmt["$bumpmap"].as<uf::stl::string>("") == "brick/wall_normal" );
	EXPECT_TRUE( vmt["$fallback"].as<uf::stl::string>("none") == "none" );
	EXPECT_TRUE( vmt["$envmap"].as<uf::stl::string>("") == "env_cubemap" );
	EXPECT_EQ( vmt["$dx8only"].as<int>(-1), -1 );
	EXPECT_TRUE( vmt["resultvar"].as<uf::stl::string>("none") == "none" );
	EXPECT_TRUE( vmt["sineperiod"].as<uf::stl::string>("none") == "none" );

	uf::Serializer none;
	EXPECT_FALSE( ext::valve::parseVmt( none, "// nothing but a comment\n" ) );

	uf::Serializer patch;
	EXPECT_TRUE( ext::valve::parseVmt( patch, R"vmt(
"patch" { "include" "materials/not/a/material.vmt" "insert" { "$color" "[1 0 0]" } "replace" { "$alphatest" 1 } }
)vmt" ) );
	EXPECT_TRUE( patch["$color"].as<uf::stl::string>("") == "[1 0 0]" );
	EXPECT_EQ( patch["$alphatest"].as<int>(0), 1 );
	EXPECT_TRUE( patch["shader"].as<uf::stl::string>("none") == "none" );
})

TEST(Vmt_APatchIsTheMaterialItIncludesWithItsOwnOverIt, {
	if ( !available() ) return;
	uf::Serializer vmt;
	EXPECT_TRUE( ext::valve::parseVmt( vmt, R"vmt(
"patch" { "include" "materials/models/pigeon/pigeon_sheet.vmt" "insert" { "$color" "[1 0 0]" } "replace" { "$alphatestreference" 0.25 } }
)vmt" ) );
	EXPECT_EQ( vmt["$alphatest"].as<int>(0), 1 ); // the pigeon's
	EXPECT_FALSE( vmt["$basetexture"].as<uf::stl::string>("").empty() );
	EXPECT_FALSE( vmt["shader"].as<uf::stl::string>("").empty() );
	EXPECT_TRUE( vmt["$color"].as<uf::stl::string>("") == "[1 0 0]" ); // its own
	EXPECT_NEAR( vmt["$alphatestreference"].as<float>(0.0f), 0.25f, 1.0e-4f );
})

TEST(Mdl_AHumansIkChainsAreItsArmsAndLegsWithTheirPolesAndLimits, {
	if ( !available() ) return;
	Model model;
	auto& chains = model.graph.metadata["ik"];
	EXPECT_TRUE( ext::json::isArray( chains ) && chains.size() == 4 );
	uf::stl::unordered_map<uf::stl::string, ext::json::Value> byName;
	ext::json::forEach( chains, [&]( ext::json::Value& chain ){ byName[chain["name"].as<uf::stl::string>( "" )] = chain; });
	for ( auto name : { "rhand", "lhand", "rfoot", "lfoot" } ) EXPECT_TRUE( byName.count( name ) == 1 );
	if ( byName.count( "rfoot" ) == 0 ) return;
	auto& leg = byName["rfoot"];
	EXPECT_TRUE( leg["joints"].size() == 3 );
	EXPECT_TRUE( leg["joints"][0].as<uf::stl::string>( "" ) == "ValveBiped.Bip01_R_Thigh" && leg["joints"][1].as<uf::stl::string>( "" ) == "ValveBiped.Bip01_R_Calf" && leg["joints"][2].as<uf::stl::string>( "" ) == "ValveBiped.Bip01_R_Foot" );
	EXPECT_TRUE( ext::json::isArray( leg["pole"] ) && leg["pole"].size() == 3 );
	EXPECT_TRUE( ext::json::isObject( leg["limits"]["ValveBiped.Bip01_R_Calf"] ) ); // the knee has limits, from the .phy
	EXPECT_TRUE( leg["limits"]["ValveBiped.Bip01_R_Calf"]["rest"].size() == 4 );
})

// raised leg bends the knee the right way, the pole is in the thigh's axes which are rolled in the skin pose
TEST(Mdl_ALegIsSolvedToATargetWithItsKneeForward, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& graph = model.graph;
	graph.metadata["renderer"]["skinned"] = true;
	uf::graph::metadataChanged( graph );
	uf::graph::animate( graph, "idle_subtle" );
	for ( int i = 0; i < 12; ++i ) uf::graph::updateAnimation( graph, 1.0f / 60.0f );
	auto where = [&]( const char* name ) {
		for ( auto& node : graph.nodes ) if ( node.name == name ) return uf::transform::flatten( node.transform ).position;
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	const auto hip = where( "ValveBiped.Bip01_R_Thigh" ), foot = where( "ValveBiped.Bip01_R_Foot" );
	const pod::Vector3f target = { foot.x, foot.y + 0.25f, foot.z + 0.2f };
	EXPECT_TRUE( uf::graph::ikTarget( graph, "rfoot", target ) );
	uf::graph::updateAnimation( graph, 1.0f / 60.0f );
	const auto knee = where( "ValveBiped.Bip01_R_Calf" ), reached = where( "ValveBiped.Bip01_R_Foot" );
	EXPECT_NEAR( uf::vector::norm( reached - target ), 0.0f, 0.01f );
	const auto line = ( hip + reached ) * 0.5f;
	EXPECT_GT( knee.z - line.z, 0.05f );

	// and it is let go: the leg is as the animation has it
	EXPECT_TRUE( uf::graph::ikRelease( graph, "rfoot" ) );
	uf::graph::updateAnimation( graph, 1.0f / 60.0f );
	EXPECT_NEAR( uf::vector::norm( where( "ValveBiped.Bip01_R_Foot" ) - foot ), 0.0f, 0.02f );
})

TEST(Mdl_ACitizenStandsWithOneFootOnAStep, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& graph = model.graph;
	graph.metadata["renderer"]["skinned"] = true;
	graph.metadata["rig"]["ground"]["feet"][0] = "rfoot"; graph.metadata["rig"]["ground"]["feet"][1] = "lfoot";
	graph.metadata["rig"]["ground"]["rate"] = 1000.0f;
	uf::graph::metadataChanged( graph );

	pod::World world;
	uf::Object floorObject, stepObject;
	auto& floor = uf::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
	uf::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
	floor.transform->position = { 0, -0.5f, 0 }; // its top is at 0
	auto& step = uf::physics::create( world, stepObject, 0.0f, pod::Vector3f{} );
	uf::physics::initialize( step, pod::OBB{ .center = {}, .extent = { 2.5f, 0.125f, 5 } } );
	step.transform->position = { 2.5f, 0.125f, 0 };
	uf::physics::substep( world, 1.0f / 60.0f, 1 );
	graph.rig.ground.world = &world;

	uf::graph::animate( graph, "idle_subtle" );
	for ( int i = 0; i < 30; ++i ) uf::graph::updateAnimation( graph, 1.0f / 60.0f );
	auto where = [&]( const char* name ) {
		for ( auto& node : graph.nodes ) if ( node.name == name ) return uf::transform::flatten( node.transform ).position;
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	const auto right = where( "ValveBiped.Bip01_R_Foot" ), left = where( "ValveBiped.Bip01_L_Foot" );
	EXPECT_NEAR( right.y - left.y, 0.25f, 0.02f ); // one on the step and one on the floor
	EXPECT_NEAR( left.y, 0.1087f, 0.03f );
	EXPECT_GT( graph.rig.chains.size(), (size_t) 0 );

	uf::physics::destroy( stepObject );
	uf::physics::destroy( floorObject );
	graph.rig.ground.world = NULL;
})

TEST(Mdl_AWalkingAnimationSaysWhenEachFootIsDown, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "walk_all" );
	auto& rules = model.graph.metadata["rig"]["rules"]["walk_all"];
	EXPECT_TRUE( ext::json::isArray( rules ) && rules.size() == 2 );
	if ( !ext::json::isArray( rules ) || rules.size() != 2 ) return;
	for ( size_t i = 0; i < 2; ++i ) {
		auto& rule = rules[i];
		const bool left = rule["chain"].as<uf::stl::string>( "" ) == "lfoot";
		EXPECT_TRUE( left || rule["chain"].as<uf::stl::string>( "" ) == "rfoot" );
		EXPECT_EQ( rule["type"].as<int>( 0 ), 3 ); // on the ground
		EXPECT_NEAR( rule["start"].as<float>( 0 ), left ? 0.9333f : 0.4333f, 2.0e-3f );
		EXPECT_NEAR( rule["peak"].as<float>( 0 ), left ? 1.1667f : 0.6667f, 2.0e-3f );
		EXPECT_NEAR( rule["tail"].as<float>( 0 ), left ? 1.7f : 1.2f, 2.0e-3f );
		EXPECT_NEAR( rule["end"].as<float>( 0 ), left ? 1.9333f : 1.4333f, 2.0e-3f );
	}
})

// citizen walk: with foot locks a planted foot does not slide, without it does
TEST(Mdl_ACitizenWalkingWithFootLocksDoesNotSlideItsFeet, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	auto slide = [&]( bool lock ) {
		Model model( "walk_all" );
		auto& graph = model.graph;
		graph.metadata["renderer"]["skinned"] = true;
		graph.metadata["rig"]["ground"]["feet"][0] = "rfoot"; graph.metadata["rig"]["ground"]["feet"][1] = "lfoot";
		graph.metadata["rig"]["ground"]["lock"] = lock;
		uf::graph::metadataChanged( graph );
		pod::World world;
		uf::Object floorObject, entity;
		auto& floor = uf::physics::create( world, floorObject, 0.0f, pod::Vector3f{} );
		uf::physics::initialize( floor, pod::OBB{ .center = {}, .extent = { 20, 0.5f, 20 } } );
		floor.transform->position = { 0, -0.5f, 0 };
		uf::physics::substep( world, 1.0f / 60.0f, 1 );
		graph.rig.ground.world = &world;
		graph.root.entity = &entity;
		auto& transform = entity.getComponent<pod::Transform<>>();
		uf::graph::animate( graph, "walk_all" );
		auto& animation = model.storage().animations[graph.sequence.front()];
		auto where = [&]( const char* name ) {
			for ( auto& node : graph.nodes ) if ( node.name == name ) return uf::transform::flatten( node.transform ).position;
			return pod::Vector3f{ NAN, NAN, NAN };
		};
		float worst = 0.0f, first = NAN;
		for ( int frame = 0; frame < 120; ++frame ) {
			transform.position.z += 0.3f / 60.0f; // the entity: 0.3 m a second
			uf::graph::updateAnimation( graph, 1.0f / 60.0f );
			const float phase = animation.cur / animation.end;
			if ( phase < 0.5f ) first = NAN; // a step of its own in each cycle
			if ( frame > 20 && phase > 0.74f && phase < 0.97f ) {
				const float z = transform.position.z + where( "ValveBiped.Bip01_R_Foot" ).z;
				if ( std::isnan( first ) ) first = z;
				worst = std::max( worst, std::fabs( z - first ) );
			}
		}
		graph.root.entity = NULL;
		graph.rig.ground.world = NULL;
		uf::physics::destroy( floorObject );
		return worst;
	};
	const float locked = slide( true ), free = slide( false );
	EXPECT_LT( locked, 0.01f ); // the foot is where it was put down
	EXPECT_GT( free, 0.05f );
})

TEST(Mdl_AJiggleBoneIsASpringBoneWithTheModelsOwnNumbers, {
	const uf::stl::string sack = "valve://models/props_hive/websackceiling04.mdl";
	if ( !uf::vfs::exists( sack ) ) return;
	Model model( NULL, sack );
	auto& springs = model.graph.metadata["springs"];
	EXPECT_TRUE( ext::json::isArray( springs ) && springs.size() >= 1 );
	if ( !ext::json::isArray( springs ) || springs.empty() ) return;
	auto& spring = springs[0];
	bool named = false;
	for ( auto& node : model.graph.nodes ) named = named || node.name == spring["bone"].as<uf::stl::string>( "" );
	EXPECT_TRUE( named );
	EXPECT_TRUE( ( spring["flags"].as<uint32_t>( 0 ) & ( pod::SpringBone::FLEXIBLE | pod::SpringBone::RIGID ) ) != 0 );
	EXPECT_GT( spring["length"].as<float>( 0.0f ), 0.0f );
	pod::Vector3f left = uf::vector::decode( spring["axes"]["left"], pod::Vector3f{} ), up = uf::vector::decode( spring["axes"]["up"], pod::Vector3f{} ), forward = uf::vector::decode( spring["axes"]["forward"], pod::Vector3f{} );
	EXPECT_NEAR( uf::vector::dot( left, up ), 0.0f, 1.0e-5f ); EXPECT_NEAR( uf::vector::dot( up, forward ), 0.0f, 1.0e-5f ); EXPECT_NEAR( uf::vector::dot( left, forward ), 0.0f, 1.0e-5f );
	EXPECT_LT( uf::vector::dot( uf::vector::cross( up, forward ), left ), 0.0f );
})

// a walk goes forward, the foot that is down goes back along the body, the one that is up goes forward
TEST(Mdl_TheWalkAnimationMovesTheFootThatIsDownBackwardsAlongTheBody, {
	if ( !available() ) return;
	Model model( "walk_all" );
	auto& graph = model.graph;
	graph.metadata["renderer"]["skinned"] = true;
	uf::graph::metadataChanged( graph );
	uf::graph::animate( graph, "walk_all" );
	auto where = [&]( const char* name ) {
		for ( auto& node : graph.nodes ) if ( node.name == name ) return uf::transform::flatten( node.transform ).position;
		return pod::Vector3f{ NAN, NAN, NAN };
	};
	uf::stl::vector<pod::Vector3f> foot; uf::stl::vector<float> pelvis;
	for ( int frame = 0; frame < 120; ++frame ) {
		uf::graph::updateAnimation( graph, 1.0f / 60.0f );
		if ( frame < 20 ) continue;
		foot.emplace_back( where( "ValveBiped.Bip01_R_Foot" ) ); pelvis.emplace_back( where( "ValveBiped.Bip01_Pelvis" ).z );
	}
	float lowest = 1.0e9f, highest = -1.0e9f;
	for ( auto& f : foot ) { lowest = std::min( lowest, f.y ); highest = std::max( highest, f.y ); }
	double down = 0.0, up = 0.0; size_t downFrames = 0, upFrames = 0;
	for ( size_t i = 1; i < foot.size(); ++i ) {
		const double along = ( foot[i].z - pelvis[i] ) - ( foot[i - 1].z - pelvis[i - 1] );
		if ( foot[i].y < lowest + 0.15f * ( highest - lowest ) ) { down += along; ++downFrames; }
		else if ( foot[i].y > lowest + 0.6f * ( highest - lowest ) ) { up += along; ++upFrames; }
	}
	EXPECT_TRUE( downFrames > 5 && upFrames > 5 );
	EXPECT_LT( down, 0.0 );
	EXPECT_GT( up, 0.0 );
})
#endif
