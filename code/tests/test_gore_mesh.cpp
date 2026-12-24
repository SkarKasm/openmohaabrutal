// gore_mesh_test.cpp -- builds a skinned cylinder "body" through Gore_LoadMesh (the path the
// OpenMoHAA SKD loader takes), shoots it and checks the skin gets a hole, the wound walls appear
// and blood runs start. No game, no renderer:
//   built by CMake as test_gore_mesh (cmake/tests/gore.cmake), or by hand from code/tests:
//   g++ -O1 -std=c++17 test_gore_mesh.cpp ../cgame/gore/gorecore.cpp ../cgame/gore/bloodruns.cpp ../cgame/cg_gore.cpp -o t
#include "../cgame/cg_gore.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <vector>

static int fails = 0;
#define CHECK( c, ... ) do { if ( !( c ) ) { printf( "FAIL: " __VA_ARGS__ ); printf( "\n" ); fails++; } else { printf( "ok: " __VA_ARGS__ ); printf( "\n" ); } } while ( 0 )

static void Ident( float *p, float x, float y, float z ) {
	memset( p, 0, 12 * sizeof( float ) );
	p[0] = p[4] = p[8] = 1;
	p[9] = x; p[10] = y; p[11] = z;
}

int main() {
	const float unit = 0.02f;           // OpenMoHAA-ish: about 0.02 m a unit
	const int RINGS = 24, SEG = 24;
	const float R = 7.0f, H = 60.0f;    // a 14 unit (28 cm) wide, 120 cm tall trunk
	Gore_SetUnits( unit );

	// bones: 0 pelvis at z 0, 1 spine at z 30
	float rest[24];
	Ident( rest, 0, 0, 0 );
	Ident( rest + 12, 0, 0, 30 );
	int parents[2] = { -1, 0 }, flags[2] = { 0, 0 };
	char names[64] = { 0 };
	strcpy( names, "Bip01 Pelvis" );
	strcpy( names + 32, "Bip01 Spine" );

	std::vector<int> tri, wFirst;
	std::vector<float> nrm;
	std::vector<goreWeight_t> wts;
	// a closed cylinder: rings of SEG vertexes plus two caps
	for ( int r = 0; r <= RINGS; r++ ) {
		float z = H * r / RINGS;
		for ( int s = 0; s < SEG; s++ ) {
			float a = 2 * 3.14159265f * s / SEG;
			float x = R * cosf( a ), y = R * sinf( a );
			int bone = z < 30 ? 0 : 1;
			goreWeight_t w = { bone, 1.0f, { x, y, z - ( bone ? 30.0f : 0.0f ) } };
			wFirst.push_back( (int)wts.size() );
			wts.push_back( w );
			nrm.push_back( cosf( a ) ); nrm.push_back( sinf( a ) ); nrm.push_back( 0 );
		}
	}
	int capLo = (int)wFirst.size();
	{ goreWeight_t w = { 0, 1, { 0, 0, 0 } }; wFirst.push_back( (int)wts.size() ); wts.push_back( w ); nrm.insert( nrm.end(), { 0, 0, -1 } ); }
	int capHi = (int)wFirst.size();
	{ goreWeight_t w = { 1, 1, { 0, 0, H - 30 } }; wFirst.push_back( (int)wts.size() ); wts.push_back( w ); nrm.insert( nrm.end(), { 0, 0, 1 } ); }
	int numVerts = (int)wFirst.size();
	wFirst.push_back( (int)wts.size() );
	for ( int r = 0; r < RINGS; r++ ) {
		for ( int s = 0; s < SEG; s++ ) {
			int a = r * SEG + s, b = r * SEG + ( s + 1 ) % SEG, c = a + SEG, d = b + SEG;
			tri.insert( tri.end(), { a, b, d, a, d, c } );
		}
	}
	for ( int s = 0; s < SEG; s++ ) {
		tri.insert( tri.end(), { capLo, ( s + 1 ) % SEG, s } );
		tri.insert( tri.end(), { capHi, RINGS * SEG + s, RINGS * SEG + ( s + 1 ) % SEG } );
	}
	goreSurface_t surf = { numVerts, (int)tri.size() / 3, tri.data(), nrm.data(), wFirst.data(), wts.data() };

	// a 0.6 inch voxel, in model units
	float cell = 0.6f * 0.0254f / unit;
	int model = Gore_LoadMesh( &surf, 1, rest, 2, parents, flags, names, cell );
	CHECK( model > 0, "Gore_LoadMesh made model %d", model );
	if ( model <= 0 ) {
		return 1;
	}
	int body = Gore_NewBody( model );
	CHECK( body > 0, "Gore_NewBody gave body %d", body );

	// a rifle round straight through the chest (posed as the rest pose, moved 100 units over)
	float pose[24];
	memcpy( pose, rest, sizeof( pose ) );
	float point[3] = { -R - 2, 0, 40 }, dir[3] = { 1, 0, 0 };
	goreShot_t r;
	int took = Gore_Shot( body, pose, point, dir, 0.011f, 0.02f, 0.65f, &r );
	CHECK( took && r.cells > 0, "the shot carved %d voxels (%d bone), %.1f units through, %s", r.cells, r.boneCells, r.length,
		   r.exited ? "out the back" : "stayed in" );

	static const float white[3] = { 255, 255, 255 }, none[3] = { 0, 0, 0 }, up[3] = { 0, 0, 1 };
	const vrGoreDraw_t *d = Gore_Draw( body, pose, white, none, up );
	CHECK( d != NULL, "Gore_Draw gave a drawing" );
	if ( d ) {
		CHECK( d->numSurfaces == 1, "one surface (%d)", d->numSurfaces );
		CHECK( d->surf[0].numKeep >= 0 && d->surf[0].numKeep < surf.numTriangles,
			   "skin keeps %d of %d triangles whole, %d pieces round the holes", d->surf[0].numKeep, surf.numTriangles, d->surf[0].numSub );
		CHECK( d->numFleshIndexes > 0, "wound walls: %d vertexes, %d triangles", d->numFleshVerts, d->numFleshIndexes / 3 );
	}

	// blood runs (TTWVR's): a wound starts some, and they move on over a second
	Gore_RunsSettings( ( 1.0f / unit ) / 70.0f, 24, 1.0f );     // game units to one of TTWVR's (70 a metre)
	float hint[3] = { -1, 0, 0 };
	int runs = Gore_Bleed( body, pose, r.restEntry, hint, 2.4f, 0, 1234u );
	CHECK( runs > 0, "the wound started %d blood runs", runs );
	float drips[8 * 6], down[3] = { 0, 0, -1 };
	int totalDrips = 0;
	for ( int t = 0; t <= 3000; t += 16 ) {
		totalDrips += Gore_RunsFrame( body, pose, down, t, drips, 8 );
	}
	int live = 0, count = Gore_RunsCount( body, &live );
	d = Gore_Draw( body, pose, white, none, up );
	CHECK( count > 0, "%d runs on the body after 3 s (%d still running), %d drops fell", count, live, totalDrips );
	CHECK( d && d->numFleshIndexes > 0, "flesh and runs drawn: %d triangles", d ? d->numFleshIndexes / 3 : 0 );

	// a second body of the same model is clean
	int clean = Gore_NewBody( model );
	d = Gore_Draw( clean, pose, white, none, up );
	CHECK( !d || d->surf[0].numKeep < 0, "a fresh body of the model is untouched" );

	Gore_Shutdown();
	printf( fails ? "%d FAILED\n" : "all passed\n", fails );
	return fails ? 1 : 0;
}
