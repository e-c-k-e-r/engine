#include <uf/engine/gui/panel.h>
#include <uf/utils/tests/tests.h>

namespace {
	bool near( const pod::Vector4f& a, const pod::Vector4f& b ) { return std::fabs( a.x - b.x ) < 1e-3f && std::fabs( a.y - b.y ) < 1e-3f && std::fabs( a.z - b.z ) < 1e-3f && std::fabs( a.w - b.w ) < 1e-3f; }
	ext::json::Value parsed( const char* text ) { ext::json::Value j; ext::json::decode( j, uf::stl::string( text ) ); return j; }
	uf::gui::Panel* block( uf::gui::Panel* parent, const pod::Vector2f& size, uf::gui::Dock dock = uf::gui::Dock::NONE ) {
		auto* p = parent->add( uf::gui::make( "panel" ) );
		p->size = size; p->dock = dock;
		return p;
	}
}

// a skin says what differs from its base: colours 0 to 1 or 0 to 255, both corners by one number, a bevel by its style (`test GuiSkin`)
TEST(GuiSkin_ASkinIsReadOverItsBase, {
	uf::gui::Skin base;
	base.ground = { 0.1f, 0.2f, 0.3f, 0.4f };
	const auto s = uf::gui::parseSkin( ::parsed( R"({ "style": "bevel", "round": 4, "size": 20, "colors": { "accent": [ 255, 0, 0, 255 ], "text": [ 0.5, 0.5, 0.5 ] } })" ), base );
	EXPECT_TRUE( s.bevel );
	EXPECT_NEAR( s.round, 4.0f, 1e-6f );
	EXPECT_NEAR( s.roundControl, 4.0f, 1e-6f );
	EXPECT_NEAR( s.size, 20.0f, 1e-6f );
	EXPECT_TRUE( near( s.accent, { 1, 0, 0, 1 } ) );
	EXPECT_TRUE( near( s.text, { 0.5f, 0.5f, 0.5f, 1 } ) );
	EXPECT_TRUE( near( s.ground, base.ground ) ); // (what it does not say is its base's)
	const auto t = uf::gui::parseSkin( ::parsed( R"({ "round": { "panel": 6, "control": 0 } })" ), s );
	EXPECT_NEAR( t.round, 6.0f, 1e-6f );
	EXPECT_NEAR( t.roundControl, 0.0f, 1e-6f );
	EXPECT_TRUE( t.bevel );
})

// a panel's skin is its own, or its parent's, up to the default
TEST(GuiSkin_APanelTakesItsParentsSkin, {
	auto* root = uf::gui::make( "panel" );
	auto* middle = root->add( uf::gui::make( "panel" ) );
	auto* leaf = middle->add( uf::gui::make( "button" ) );
	EXPECT_TRUE( &uf::gui::skinOf( *leaf ) == &uf::gui::skin() );
	root->skin = "source";
	EXPECT_TRUE( &uf::gui::skinOf( *leaf ) == &uf::gui::skin( "source" ) );
	middle->skin = "default";
	EXPECT_TRUE( &uf::gui::skinOf( *leaf ) == &uf::gui::skin( "default" ) );
	delete root;
})

// children taller than a scrolled panel are laid out in all they need, moved up by how far it is scrolled (no further than their end), beside its bar
TEST(GuiPanel_AScrolledPanelMovesItsChildrenUp, {
	auto* root = uf::gui::make( "panel" );
	auto* list = root->add( uf::gui::make( "panel" ) );
	list->size = { 200, 100 }; list->scroll = true;
	uf::stl::vector<uf::gui::Panel*> rows;
	for ( int i = 0; i < 5; ++i ) rows.emplace_back( block( list, { 0, 40 }, uf::gui::Dock::TOP ) );
	list->scrolled = 50;
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	const float bar = uf::gui::skinOf( *list ).bar;
	EXPECT_NEAR( list->content, 200.0f, 1e-3f );
	EXPECT_TRUE( near( rows[0]->box, { 0, -50, 200 - bar, 40 } ) );
	EXPECT_TRUE( near( rows[2]->box, { 0, 30, 200 - bar, 40 } ) );
	list->scrolled = 1000;
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_NEAR( list->scrolled, 100.0f, 1e-3f );
	// (short enough, no bar and no scroll)
	for ( int i = 0; i < 3; ++i ) list->remove( list->children.back() );
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_NEAR( list->scrolled, 0.0f, 1e-3f );
	EXPECT_NEAR( rows[0]->box.z, 200.0f, 1e-3f );
	delete root;
})

// a flow lays its children out left to right, the next row under the tallest of the last when the width is used
TEST(GuiPanel_AFlowWrapsAtItsWidth, {
	auto* root = uf::gui::make( "panel" );
	auto* icons = root->add( uf::gui::make( "panel" ) );
	icons->size = { 100, 0 }; icons->fit = true; icons->flow = true; icons->spacing = 10;
	auto* a = block( icons, { 40, 20 } );
	auto* b = block( icons, { 40, 30 } );
	auto* c = block( icons, { 40, 20 } );
	uf::gui::layout( *root, { 0, 0, 800, 600 } );
	EXPECT_TRUE( near( a->box, { 0, 0, 40, 20 } ) );
	EXPECT_TRUE( near( b->box, { 50, 0, 40, 30 } ) );
	EXPECT_TRUE( near( c->box, { 0, 40, 40, 20 } ) );
	EXPECT_NEAR( icons->box.w, 60.0f, 1e-3f ); // (it fits its rows)
	delete root;
})

// a click checks a box (and unchecks it), and it tells what it is now
TEST(GuiWidgets_ACheckboxIsCheckedByAClick, {
	auto* box = (uf::gui::Checkbox*) uf::gui::make( "checkbox" );
	uf::stl::vector<bool> told;
	box->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { told.emplace_back( e.value.as<bool>( false ) ); } );
	box->fire( uf::gui::Event{ "click" } );
	box->fire( uf::gui::Event{ "click" } );
	EXPECT_FALSE( box->checked );
	EXPECT_EQ( told.size(), (size_t) 2 );
	EXPECT_TRUE( told[0] && !told[1] );
	box->enabled = false;
	box->fire( uf::gui::Event{ "click" } );
	EXPECT_FALSE( box->checked );
	delete box;
})

// a slider's value is kept between its ends and rounded to its decimals; only a value that is another is a change; a step is a twentieth of it
TEST(GuiWidgets_ASlidersValueIsClampedAndRounded, {
	auto* slider = (uf::gui::Slider*) uf::gui::make( "slider" );
	slider->min = 0; slider->max = 5; slider->decimals = 1;
	int changes = 0;
	slider->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& ) { ++changes; } );
	slider->to( 1.234f );
	EXPECT_NEAR( slider->value, 1.2f, 1e-5f );
	slider->to( 1.24f );
	slider->to( 9.0f );
	EXPECT_NEAR( slider->value, 5.0f, 1e-5f );
	EXPECT_EQ( changes, 2 );
	slider->fire( uf::gui::Event{ "step", {}, -1.0f } );
	EXPECT_NEAR( slider->value, 4.7f, 1e-5f ); // (5 / 20, to a decimal)
	delete slider;
})

// a field is typed into at its caret, a key at a time; a numeric one keeps what a number has; Enter submits it and lets the keyboard go
TEST(GuiWidgets_AnEntryIsTypedIntoAtItsCaret, {
	auto* entry = (uf::gui::Entry*) uf::gui::make( "entry" );
	uf::stl::string submitted;
	entry->on( "submit", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { submitted = e.value.as<uf::stl::string>( "" ); } );
	entry->insert( "abc" );
	entry->key( "Left", false );
	entry->insert( "X" );
	EXPECT_EQ( entry->text, uf::stl::string( "abXc" ) );
	entry->key( "BackSpace", false );
	entry->key( "Home", false );
	entry->key( "Delete", false );
	EXPECT_EQ( entry->text, uf::stl::string( "bc" ) );
	entry->key( "Enter", false );
	EXPECT_EQ( submitted, uf::stl::string( "bc" ) );
	entry->numeric = true; entry->text.clear(); entry->caret = 0;
	entry->insert( "-1a2.5e" );
	EXPECT_EQ( entry->text, uf::stl::string( "-12.5" ) );
	delete entry;
})

// a list's items are its rows; a click on one chooses it, the list tells which, and gives what it stands for
TEST(GuiWidgets_AListsItemsAreRowsToChoose, {
	auto* list = (uf::gui::List*) uf::gui::make( ::parsed( R"({ "kind": "list", "items": [ "a", "b", { "text": "c", "value": 3 } ] })" ) );
	EXPECT_EQ( list->children.size(), (size_t) 3 );
	int told = -1;
	list->on( "change", [&]( uf::gui::Panel&, const uf::gui::Event& e ) { told = e.value.as<int>( -1 ); } );
	list->children[2]->fire( uf::gui::Event{ "click" } );
	EXPECT_EQ( list->chosen, 2 );
	EXPECT_EQ( told, 2 );
	EXPECT_EQ( list->get( "text" ).as<uf::stl::string>( "" ), uf::stl::string( "c" ) );
	EXPECT_EQ( list->get( "value" ).as<int>( 0 ), 3 );
	delete list;
})

// tabs show the page that is chosen; a window's children are under its title bar, and its close hides it unless something takes the close
TEST(GuiWidgets_TabsShowOnePageAndAWindowCloses, {
	auto* tabs = (uf::gui::Tabs*) uf::gui::make( ::parsed( R"({ "kind": "tabs", "active": 1, "children": [ { "title": "A" }, { "title": "B" }, { "title": "C" } ] })" ) );
	uf::gui::layout( *tabs, { 0, 0, 400, 300 } );
	EXPECT_TRUE( !tabs->children[0]->visible && tabs->children[1]->visible && !tabs->children[2]->visible );
	EXPECT_NEAR( tabs->children[1]->box.y, tabs->strip( uf::gui::skinOf( *tabs ) ), 1e-3f );
	delete tabs;

	auto* window = (uf::gui::Window*) uf::gui::make( ::parsed( R"({ "kind": "window", "size": [ 300, 200 ], "children": [ { "dock": "fill" } ] })" ) );
	uf::gui::layout( *window, { 0, 0, 800, 600 } );
	EXPECT_NEAR( window->children[0]->box.y, window->bar( uf::gui::skinOf( *window ) ), 1e-3f );
	window->fire( uf::gui::Event{ "back" } );
	EXPECT_FALSE( window->visible );
	window->visible = true;
	window->on( "close", []( uf::gui::Panel&, const uf::gui::Event& ) {} );
	window->fire( uf::gui::Event{ "back" } );
	EXPECT_TRUE( window->visible );
	delete window;
})
