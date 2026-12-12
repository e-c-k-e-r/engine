# `ext/`

This section of the project orchestrates the engine's systems and extends it for the overall program, and is intended to hold anything that isn't crucial to the underlying engine itself.

In the past, this compiled to its own DLL, but for the most part it's better to compile as one DLL. Most of these files migrated under `engine/ext/`.

## Files

### `ext/main.cpp`

This file handles loading settings from `./data/config.json` and initializes the engine's systems accordingly.

After everything is initialized, the main scene is requested for loading. From there, the tick and render loops are handled, as well as """garbage collection""" and thread orchestration.

On exit, cleanup is handled gracefully, as segfaulting is not a valid exit path.

### `ext/behaviors/`

This folder handles extended engine logic for the program. While most of these can live within the engine (and later should), they're separated off to here to serve as references when implementing the engine for use in a program.

#### `ext/behaviors/audio/bgm/`

The `ext::AudioEmitterBehavior` behavior handles logic for playing (emitting) sound from an entity, or the background music for a scene.

Invoking the `bgm:Play.%UID%` hook will signal for this behavior to play a track, but tracks can be defined through an entity's `bgm.tracks` metadata.

Invoking the `sound:Emit.%UID%` hook will signal for this behavior to emit a sound. Most of the parameters through OpenAL can be set through this payload.

#### `ext/behaviors/baking/`

The `ext::BakingBehavior` behavior handles orchestrating the rendering system to bake lightmaps for a scene.

#### `ext/behaviors/craeture/`

The `ext::CraetureBehavior` behavior serves as a barebone behavior for NPCs.

In reality it's barebones due to most of an entity's data being handled through its JSON.

Additional player logic is defined through `/data/entity/scripts/craeture.lua`

#### `ext/behaviors/gui/panel/`

A Gui is one entity of the type `Panel`: its `metadata.panel` defines a tree of panels (`uf::gui`, `engine/gui/`), which are not entities. Each is laid out in Gui pixels inside its parent every frame (an anchor, a pivot and a position; a size in pixels or `"N%"` of its parent; `fit` to what it holds; docked to an edge or `fill`; one after another in a `flow`), drawn over it, and given the mouse when it is the front-most under it. A definition's `on` calls hooks on the entity for an event (`click`, `double`, `press`, `release`, `drag`, `enter`, `leave`, `wheel`, `select`, `back`, `step`, `change`, `submit`, `close`, `use`; the payload has the panel's name, the event and its value), and a script reaches the panels through the entity (`ent:panel( "name" )`: `get`, `set`, `on`, `find`, `add`, `remove`, `animate`). A `modal` Gui takes the keys while it is shown (Up, Down, Left, Right, Enter, Escape, Tab, and a pad's): Up and Down go to what is chosen first (a list's rows, a tree's nodes) and on to the next control at its ends; Tab always goes on. `gui` in the console lists every panel's box; `gui open <file>` opens a Gui.

The kinds of panel: `panel`, `label`, `image`, `button` (`plain`: its text alone; an `icon`), `checkbox`, `slider` (`min`, `max`, `decimals`), `entry` (a line typed into: it has the keyboard until Enter, Escape or a click elsewhere), `window` (moved by its title bar, `closable`, `sizable`; a `close` nothing takes hides it, and `gui:Close.%UID%` closes its Gui), `tabs` (its children are pages, named by their `title`), `list` (`items` to choose from, `use` on a row clicked twice; `columns` give it a header that sorts it), `tree` (`items` of nodes in nodes, opened by their arrows, Right and Left), `dropdown` (its `items` in a list that opens over everything), `progress`, and what an inspector edits: `number` (dragged across, and on past the window's edges with the mouse wrapped round as Blender's are, or clicked and typed into; `speed`, `min`, `max`, `integer`), `vector` (numbers side by side, X Y Z), `colour` (its components and a swatch that opens a picker, the components under the swatch when it is narrow; `hdr`, `alpha`) and `section` (a header that opens and closes what is under it), and `imgui` (`uf::gui::Imgui`, from C++: its `content` makes imgui's widgets in it each frame, in a context of its own whose popups stay in its box, drawn through the Gui's triangles where it is among the panels in its skin's colours and font; it has the mouse while it is over it, the keyboard while a field of it is typed into; `gui imgui` opens imgui's demo in one). Any panel can `scroll` its children (`true`, `"x"`, `"both"`: bars beside and under them when they are bigger), be `resizable` by its edge when it is docked (a side panel, `[ least, most ]`), have a context `menu` (right-clicked: a `menu` event with what was chosen) and a `tooltip`; a panel that is not `enabled` disables what is in it. `entities/test/widgets.json` has each of them.

How the panels look is a skin, `skins/<name>.json`: colours, fonts (a list: the first in `fonts/`), corners, and flat (what is lit has an accent's edge: the console's look, `default`) or bevelled (raised and sunken edges: `source`). A skin says only what differs from the defaults or its `base`, and can draw a part from an image cut in nine (`images`: `panel`, `window`, `button`, `button.hover`, `field`, `tab`, `knob`, `grip`, `check`, `selection`, ...). A skin's `scheme` reads a Source game's `resource/SourceScheme.res` (`ext::valve::loadScheme`) over what it says: `source` is Half-Life 2's where Steam has it. `engine.gui.skin` (or `gui skin <name>`, which reads it again) is the default, and a panel's `skin` is its own and its children's.

Menus opened with `menu:Open` load under the scene. While a `modal` Gui is shown, the player has no control and the cursor is out.

The spawn menu (`entities/gui/spawn`) is loaded with the player and shown while Q is held (once its search is typed into, until Q again or Escape): the models of the mounted games by folder (`io.list( "valve://models/", "mdl", true )`) or found by their names, and the entities its metadata lists, each spawned where the player looks by a click (a model in a box fitted to it once it is in, of the model's own mass, `spawn.mass` when it says none). A model's tile shows its icon once it is drawn: `io.icon( model, size )` draws a model's picture on the CPU on the async thread (loaded into a storage of its own: not the scene's, nothing on the GPU; two at a time, so a prop spawned meanwhile is not held up), caches it in `data/cache/icons`, and gives its file, `""` until then and whether it could not be drawn. An entity's `physics` box (`bounding box`, `box`, `obb`, `aabb`) with no size given, on an entity that loads a model of its own, waits for the model and is fitted to it (`"model mass": true` takes the model's own mass, a Source model's header).

##### The `Gui` rendermode

The `Gui` rendermode layer, which the panels (an `imgui` one's too) render to, is owned by `uf::gui` (`engine/gui/`) for as long as the renderer lives, so a scene needs no manager entity for its GUI to draw.

`uf::gui` draws immediately: `rect`, `text` (a proportional or a monospace SDF font, an outline), `measure` and `clip`, asked for each frame and drawn in that order into the `Gui` rendermode (`gui card` shows a test card). Code that has something to show every frame registers it with `uf::gui::overlay( name, draw )`. The drop-down console (the backquote key) and the frame's cost (F3, or `perf [on|timeline|off]`: frame times, each thread's load, the GPU's time, and the last frame's profiler zones a thread) are drawn this way; while the console is open it has the keyboard (`uf::inputs::focus`), and gameplay reads every key as released.

#### `ext/behavior/light/`

The `ext::LightBehavior` behavior handles the logic for light sources and its shadow maps.

For the most part, this signals to the scene that this entity is a light source. If the entity is marked as a shadow caster, then the behavior handles everything for generating a shadow map. Point lights are implemented as a cubemap.

Additional logic is included to handle determining which lights get loaded when signaled through the scene, to reduce frame times.

#### `ext/behavior/player/`

The `ext::PlayerBehavior` behavior handles the primary controller, the player.

While inputs *can* be handled through hooks, it's better to instead read from `uf::inputs::kbm` (or `uf::inputs::controller`) directly to handle it. Movement is also handled here in a """Source""" style system.

Additional player logic is defined through `/data/entity/scripts/player.lua` (primarily `E`-use interactions and `F`-flashlight toggling).

This is a bit of a mess as it's a relic from prior engine iterations.

To-do: update this as most functionality has been split into separate behaviors, or relegated to the Lua script.

##### `ext/behavior/player/model/`

The `ext::PlayerModelBehavior` behavior handles the player model, as it shouldn't render in the primary render mode, but should in other render modes.

Additionally, the model should bind to the player model's `pod::Transform<>`.

#### `ext/behavior/raytrace/`

The `ext::RayTraceSceneBehavior` behavior extends the scene's behavior to handle everything for use of `VK_KHR_ray_tracing`.

#### `ext/behavior/region/`

The `ext::RegionBehavior` behavior *should* handle everything related to the chunk system. Additional chunks are loaded when the player (or other entities) requests them to load, and unloads unused chunks.

This was implemented in prior iterations of the engine, but requires a rewrite.

##### `ext/behavior/region/chunk/`

The `ext::RegionChunkBehavior` behavior *should* handle everything related to the chunk loaded through `ext::RegionBehavior`.

#### `ext/behavior/scene/`

The `ext::ExtSceneBehavior` behavior extends a scene's behavior to handle everything else related to the scene, such as:
* menus
* entity spawning
* noise generation
* binding descriptors to shaders
* skybox loading
* lag detection
* screenshots
* updating the OpenAL listener
* locking the cursor when not in a menu
* processing light information to shader buffers, and enabling/disabling used/unused lights
* gamma correction, ambient light, fog color, volume levels, and shader modes

## Behaviors

A behavior can easily be implemented and registered through macros.

An example `behavior.h`:
```
namespace ext {
	namespace SomeNameForABehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			pod::Vector3ui someVector = {};
			uf::stl::string someString = "";
		);
	}
}
```

An example `behavior.cpp`:
```
UF_BEHAVIOR_REGISTER_CPP(ext::SomeNameForABehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::SomeNameForABehavior, ticks = true, renders = false, multithread = false)
#define this (&self)
void ext::SomeNameForABehavior::initialize( uf::Object& self ) {
	// attach some components
	auto& metadata = this->getComponent<ext::SomeNameForABehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();

	// bind some hooks
	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
}
void ext::SomeNameForABehavior::tick( uf::Object& self ) {}
void ext::SomeNameForABehavior::render( uf::Object& self ){}
void ext::SomeNameForABehavior::destroy( uf::Object& self ){}
void ext::SomeNameForABehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	serializer["some vector"] = uf::vector::encode(/*this->*/someVector);
	serializer["some string"] = /*this->*/someString;
}
void ext::SomeNameForABehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	/*this->*/someVector = uf::vector::decode( serializer["some vector"], /*this->*/someVector );
	/*this->*/someString = serializer["some string"].as(/*this->*/someString);
}
```

While it's not required to specify a behavior's metadata struct (as you *can* use the JSON state of an entity), it's heavily encouraged to keep a behavior's state within the `UF_BEHAVIOR_DEFINE_METADATA` metadata struct. If you do, it's imperative to call `UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS` as it attaches hooks when an entity needs to serialize/deserialize to its JSON state (for example, for access within Lua), and the `serialize`/`deserialize` functions must be filled.