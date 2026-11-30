// A model of the game's own, as a graph (`test Mdl`). They need Half-Life 2's files, mounted from the config's VPKs, and do nothing without them. The text of Valve's formats is read by the ones further down (`test KeyValues`, `test Vmt`), which need nothing
#if UF_USE_VALVE
#include <uf/ext/valve/mdl.h>
#include <uf/ext/valve/common.h>
#include <uf/ext/valve/keyvalues.h>
#include <uf/ext/valve/vtf.h>
#include <uf/utils/io/vfs.h>
#include <cfloat>
#include <uf/utils/tests/tests.h>

namespace {
	const uf::stl::string citizen = "valve://models/humans/group01/male_02.mdl";
	bool available() { return uf::vfs::exists( citizen ) && uf::vfs::exists( "valve://models/humans/group01/male_02.phy" ); }

	struct Model {
		pod::Graph graph;
		Model( const char* animation = NULL ) {
			uf::Serializer metadata;
			if ( animation ) metadata["valve"]["animations"] = ext::json::array();
			if ( animation ) metadata["valve"]["animations"].emplace_back( animation );
			metadata["exporter"]["enabled"] = false;
			ext::valve::loadMdl( graph, citizen, metadata ); // (the loader makes the graph's storage, and hands it over to the shared one when there is one: the data is where getStorage says)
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
		EXPECT_TRUE( graph.nodes[i].parent < (int32_t) i ); // (a bone comes after the one it hangs from)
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

	// every vertex, taken into the space of the bone that moves it the most, is within a body's width of that bone (a vertex put through the wrong matrix is metres off)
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
	EXPECT_TRUE( description["collide"].size() == 13 ); // (the pairs of solids the file lets collide: a forearm against the chest, a thigh against the other)
	EXPECT_NEAR( description["mass"].as<float>(), 90.0f, 0.01f );
	EXPECT_TRUE( description["selfCollide"].as<uf::stl::string>() == "pairs" ); // (it has rules that name the pairs, which are the ones that collide)
	EXPECT_TRUE( description["bodies"][0]["surfaceprop"].as<uf::stl::string>() == "flesh" );

	float mass = 0.0f;
	bool pelvis = false;
	for ( size_t i = 0; i < description["bodies"].size(); ++i ) {
		auto& body = description["bodies"][i];
		mass += body["mass"].as<float>();
		pelvis = pelvis || body["name"].as<uf::stl::string>() == "ValveBiped.Bip01_Pelvis";
	}
	EXPECT_NEAR( mass, 90.0f, 0.5f ); // (the solids weigh what the model says it does)
	EXPECT_TRUE( pelvis );

	// a knee bends one way: the limits about its three axes, in degrees, are [0, 0], [0, 0] and [-12, 126] (the elbow's, [-149, 4])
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

	// the solid's hull is a box of points in that same space: a solid whose axes were taken the wrong way is somewhere else, and the mean of its bone's skin is not in it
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

// the model's own sequence (male_02 is studio version 44: its frames are in the model, a quaternion for each bone and a position for some; the pelvis stands 38.57 inches up and its turn is a quarter turn about
// each of Source's three axes at once)
TEST(Mdl_ASequenceInTheModelItselfIsReadToo, {
	if ( !available() ) return;
	Model model( "ragdoll" );
	auto& graph = model.graph;
	EXPECT_TRUE( graph.animations.size() == 1 );
	if ( graph.animations.size() != 1 ) return;
	auto& animation = model.storage().animations[graph.animations[0]];
	EXPECT_NEAR( animation.end, 100.0f / 30.0f, 1.0e-3f ); // (101 frames)
	bool found = false;
	for ( auto& channel : animation.channels ) {
		if ( channel.node != 0 || channel.path != "translation" ) continue;
		found = true;
		EXPECT_NEAR( animation.samplers[channel.sampler].outputs[0].y, 38.5669f * 0.0254f, 0.005f );
	}
	EXPECT_TRUE( found );
})

// a sequence of the model (they are in the models it includes, and their frames in the .ani file next to those) is an animation of the graph: a track for the position and one for the rotation of each
// of its 56 bones, a frame each 1/30 s, with the pelvis (the first bone) standing where a person's does
TEST(Mdl_ASequenceOfTheModelIsAnAnimationOfItsGraph, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& graph = model.graph;
	EXPECT_TRUE( graph.animations.size() == 1 );
	if ( graph.animations.size() != 1 ) return;
	auto& animation = model.storage().animations[graph.animations[0]];
	EXPECT_TRUE( animation.name == "idle_subtle" );
	EXPECT_TRUE( animation.channels.size() == 112 ); // (a position and a rotation for each of the 56 bones)
	EXPECT_NEAR( animation.end, 279.0f / 30.0f, 1.0e-3f ); // (280 frames)

	// the first track is the pelvis' position: 38.14 inches up in the first frame (in the file: 38.57 where the skin is made, a person's weight is a little lower in a pose)
	for ( auto& channel : animation.channels ) {
		auto& sampler = animation.samplers[channel.sampler];
		EXPECT_TRUE( sampler.inputs.size() == 280 && sampler.outputs.size() == 280 );
		if ( channel.path == "rotation" ) {
			float worst = 0.0f;
			for ( auto& q : sampler.outputs ) worst = std::max( worst, std::abs( uf::vector::norm( q ) - 1.0f ) );
			EXPECT_TRUE( worst < 1.0e-3f ); // (turns: unit quaternions)
		}
		if ( channel.node == 0 && channel.path == "translation" ) EXPECT_NEAR( sampler.outputs[0].y, 38.14f * 0.0254f, 0.01f );
	}
})

// what a material's alpha is for is its VMT's to say: a car's says where its paint reflects (`$basealphaenvmapmask`), so it is opaque, and the holes the alpha made in it were the default's; the ones that say `$translucent` and `$alphatest` are the ones that are not
TEST(Mdl_AMaterialIsOpaqueUnlessItSaysItIsNot, {
	if ( !available() ) return;
	Model model; // (a graph with a storage, the model is not what is looked at)
	auto& graph = model.graph;
	const char* names[] = { "models/props_vehicles/car005a_01", "effects/fogcards/fogcard_01a", "models/pigeon/pigeon_sheet" };
	for ( auto name : names ) impl::addMaterial( graph, name );
	impl::loadMaterialImages( graph, model.storage() );
	auto& materials = model.storage().materials;
	EXPECT_TRUE( materials["models/props_vehicles/car005a_01"].modeAlpha == pod::Material::AlphaMode::OPAQUE );
	EXPECT_TRUE( materials["effects/fogcards/fogcard_01a"].modeAlpha == pod::Material::AlphaMode::BLEND );
	EXPECT_TRUE( materials["models/pigeon/pigeon_sheet"].modeAlpha == pod::Material::AlphaMode::MASK ); // (`"$alphatest" 1`, a value with no quotes)
})

// What Valve's text is read as (`test KeyValues`): the syntax first, the way a VMT, the entity lump of a map, a .phy and Steam's .vdf each use it, then what a VMT makes of it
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
	EXPECT_TRUE( shader.get( "$alphatest" ) == "1" ); // (a value with no quotes, which a line scanner for quotes dropped)
	EXPECT_TRUE( shader.get( "$ALPHATEST" ) == "1" ); // (keys are of any case)
	EXPECT_TRUE( shader.get( "$translucent" ) == "0" );
	EXPECT_TRUE( shader.get( "$color" ) == "[1 1 1]" );
	EXPECT_TRUE( shader.get( "$tint" ) == "[0 0.5 1]" ); // (a vector with no quotes is one value, not a condition)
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
	EXPECT_TRUE( kv.get( "d" ) == "4" ); // (a line's end, either one, is not in the value)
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
	EXPECT_TRUE( pc.get( "c" ) == "3" ); // (a condition between a key and its value is not its value)
	EXPECT_TRUE( pc.find( "blk2" )->block && pc.find( "blk2" )->get( "y" ) == "1" );

	ext::valve::KeyValuesOptions console; console.defines = { "X360" };
	KeyValues x360;
	EXPECT_TRUE( read( x360, text, console ) );
	for ( auto key : { "b", "d", "f", "blk", "g" } ) EXPECT_TRUE( has( x360, key ) );
	for ( auto key : { "a", "c", "e", "blk2" } ) EXPECT_FALSE( has( x360, key ) );
})

// the entity lump of a map: blocks with no keys, a key that repeats (the outputs, in order), and a value that has braces in it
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
	EXPECT_TRUE( button.get( "OnPressed" ) == "light,TurnOn,,0.5,-1" ); // (the last)
	EXPECT_TRUE( button.find( "OnPressed" )->value == "door,Open,,0,-1" ); // (the first)
	EXPECT_TRUE( button.children[1].key == "OnPressed" && button.children[2].key == "OnPressed" ); // (and in the order they are in)
})

TEST(KeyValues_AFileThatIsNotWholeIsReadAsFarAsItGoes, {
	KeyValues kv;
	EXPECT_FALSE( read( kv, "\"a\" { \"b\" \"c\"" ) ); // never closed
	EXPECT_TRUE( kv.children.size() == 1 && kv.children[0].block && kv.children[0].get( "b" ) == "c" );

	EXPECT_FALSE( read( kv, "\"a\" \"1\" } \"b\" \"2\"" ) ); // a brace that closes nothing
	EXPECT_TRUE( kv.get( "a" ) == "1" && kv.get( "b" ) == "2" );

	EXPECT_FALSE( read( kv, "\"a\" \"1\" \"b\"" ) ); // a key with nothing
	EXPECT_TRUE( kv.get( "a" ) == "1" );
	EXPECT_FALSE( read( kv, "\"a\" \"1\" \"b\" }" ) ); // (nor is it the brace of what is not open)

	EXPECT_FALSE( read( kv, "\"a\" \"1" ) ); // a quote never closed

	const char text[] = "\"a\" \"1\"\0\"b\" \"2\""; // (what follows a .phy's text is whatever the file has)
	EXPECT_TRUE( read( kv, uf::stl::string( text, sizeof(text) - 1 ) ) );
	EXPECT_EQ( kv.children.size(), (size_t) 1 );
})

TEST(KeyValues_ABackslashIsAnEscapeOnlyWhenTheFileSaysItIs, {
	const char* text = R"kv("a" "x\\y" "b" "t\tb" "c" "say \"hi\"")kv";
	KeyValues kv;
	EXPECT_TRUE( read( kv, "\"a\" \"x\\\\y\" \"b\" \"models\\props\"" ) ); // (a path: left as it is)
	EXPECT_TRUE( kv.get( "a" ) == "x\\\\y" && kv.get( "b" ) == "models\\props" );

	ext::valve::KeyValuesOptions steam; steam.escapes = true;
	EXPECT_TRUE( read( kv, text, steam ) );
	EXPECT_TRUE( kv.get( "a" ) == "x\\y" );
	EXPECT_TRUE( kv.get( "b" ) == "t\tb" );
	EXPECT_TRUE( kv.get( "c" ) == "say \"hi\"" );
})

// Steam's own file, its paths with their backslashes doubled, in the blocks of a number each (and what is in its other blocks is not a path)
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

// A VMT is its shader and a block of what it sets: the blocks for the PC's DirectX level are in, the others and the animations of its parameters are not, and a patch is the VMT it includes under its `insert` and `replace`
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
	EXPECT_TRUE( vmt["$basetexture"].as<uf::stl::string>("") == "brick/wall" ); // (lower case, the separators of a path /)
	EXPECT_EQ( vmt["$alphatest"].as<int>(0), 1 );
	EXPECT_TRUE( vmt["$bumpmap"].as<uf::stl::string>("") == "brick/wall_normal" );
	EXPECT_TRUE( vmt["$fallback"].as<uf::stl::string>("none") == "none" );
	EXPECT_TRUE( vmt["$envmap"].as<uf::stl::string>("") == "env_cubemap" ); // (the block of the shader's name for DirectX 9 is in, the one for 8 is not)
	EXPECT_EQ( vmt["$dx8only"].as<int>(-1), -1 );
	EXPECT_TRUE( vmt["resultvar"].as<uf::stl::string>("none") == "none" );
	EXPECT_TRUE( vmt["sineperiod"].as<uf::stl::string>("none") == "none" );

	uf::Serializer none;
	EXPECT_FALSE( ext::valve::parseVmt( none, "// nothing but a comment\n" ) );

	uf::Serializer patch; // (the VMT it is of is not there: what it has is what it says)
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
	EXPECT_EQ( vmt["$alphatest"].as<int>(0), 1 ); // (the pigeon's)
	EXPECT_FALSE( vmt["$basetexture"].as<uf::stl::string>("").empty() );
	EXPECT_FALSE( vmt["shader"].as<uf::stl::string>("").empty() );
	EXPECT_TRUE( vmt["$color"].as<uf::stl::string>("") == "[1 0 0]" ); // (its own)
	EXPECT_NEAR( vmt["$alphatestreference"].as<float>(0.0f), 0.25f, 1.0e-4f );
})
#endif
