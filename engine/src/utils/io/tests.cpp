// Debug log categories (UF_MSG_DEBUG_IN): each is on or off at run time, and a line of an off category costs a test of one word, its arguments are not evaluated
#include <uf/utils/io/fmt.h>
#include <uf/utils/tests/tests.h>

namespace {
	// puts the categories back as they were, whatever the test did
	struct CategoriesGuard {
		uint32_t saved = uf::io::debugCategories;
		~CategoriesGuard() { uf::io::debugCategories = saved; }
	};
	int evaluated = 0;
	int count() { return ++evaluated; }
}

TEST(Log_EveryCategoryIsNamedAndSwitchesOnItsOwn, {
	CategoriesGuard guard;
	EXPECT_TRUE( uf::io::categoryCount() > 0 );
	for ( size_t i = 0; i < uf::io::categoryCount(); ++i ) {
		uf::stl::string name = uf::io::categoryName( i );
		EXPECT_TRUE( !name.empty() );
		uf::io::debugCategories = ~0u;
		EXPECT_TRUE( uf::io::setCategory( name, false ) );
		size_t off = 0;
		for ( size_t j = 0; j < uf::io::categoryCount(); ++j ) off += uf::io::debugCategories & ( 1u << j ) ? 0 : 1;
		EXPECT_EQ( off, (size_t) 1 ); // that one, and no other
		EXPECT_TRUE( uf::io::setCategory( name, true ) );
		EXPECT_EQ( uf::io::debugCategories, ~0u );
	}
})

TEST(Log_AllAndUnknownNames, {
	CategoriesGuard guard;
	EXPECT_TRUE( uf::io::setCategory( "all", false ) );
	EXPECT_EQ( uf::io::debugCategories, 0u );
	EXPECT_TRUE( uf::io::setCategory( "all", true ) );
	EXPECT_EQ( uf::io::debugCategories, ~0u );
	EXPECT_FALSE( uf::io::setCategory( "not a category", false ) );
	EXPECT_EQ( uf::io::debugCategories, ~0u ); // a refused name changes nothing
	EXPECT_TRUE( uf::io::describeCategories().find( "asset=on" ) != uf::stl::string::npos );
	uf::io::setCategory( "asset", false );
	EXPECT_TRUE( uf::io::describeCategories().find( "asset=off" ) != uf::stl::string::npos );
})

TEST(Log_AnOffCategoryDoesNotEvaluateItsArguments, {
	CategoriesGuard guard;
	evaluated = 0;
	uf::io::setCategory( "asset", false );
	UF_MSG_DEBUG_IN(Asset, "never built {}", count());
	EXPECT_EQ( evaluated, 0 );
	uf::io::setCategory( "asset", true );
	UF_MSG_DEBUG_IN(Asset, "built once {}", count());
	EXPECT_EQ( evaluated, 1 );
	uf::io::setCategory( "all", false );
	UF_MSG_DEBUG("uncategorised is a category too {}", count());
	EXPECT_EQ( evaluated, 1 );
})
