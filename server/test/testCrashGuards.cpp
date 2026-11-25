#include <assert.h>
#include <limits.h>
#include <stdio.h>

#include "../../gameSource/GridPos.h"

struct ObjectRecord {
    char permanent;
    int deadlyDistance;
    };

static int objectIDMask = 0x0001FFFF;
static int defaultObjectID = 1;
static ObjectRecord deadly = { true, 2 };
static ObjectRecord harmless = { true, 0 };
static ObjectRecord *idMap[] = { NULL, &deadly, &harmless, NULL };
static int mapSize = sizeof( idMap ) / sizeof( idMap[0] );
static int standingID, destinationID;
static int mapReads, movingSearches;
static bool hasMovement;

static int getMapObject( int inX, int inY ) {
    assert( inY == 17 );
    assert( inX == 5 || inX == 9 );
    mapReads++;
    return inX == 5 ? standingID : destinationID;
    }

static int getDeadlyMovingMapObject( int, int, int *outX, int *outY ) {
    movingSearches++;
    if( ! hasMovement ) {
        return 0;
        }
    *outX = 9;
    *outY = 17;
    return 1;
    }

#include "crashGuards.inc"

static const ObjectRecord *resolveCrossing( char inRiding, int inMapReads,
                                            int inMovingSearches, int *outID,
                                            GridPos *outPos ) {
    GridPos start = { 5, 17 };
    mapReads = movingSearches = 0;
    const ObjectRecord *result = getDeadlyCrossingObject(
        start, inRiding, outID, outPos );
    assert( mapReads == inMapReads && movingSearches == inMovingSearches );
    return result;
    }

int main() {
    assert( getObject( 1, false ) == &deadly );
    assert( getObject( ( 5 << 17 ) | 2, true ) == &harmless );
    assert( getObject( 0, false ) == &deadly );
    assert( getObject( 3, false ) == &deadly );
    assert( getObject( 3, true ) == NULL );
    assert( getObject( 4, false ) == &deadly );
    assert( getObject( -1, false ) == NULL );
    assert( getObject( INT_MIN, true ) == NULL );
    const int invalidDefaultIDs[] = { -1, -2, 3, 4 };
    for( int invalidDefaultID : invalidDefaultIDs ) {
        defaultObjectID = invalidDefaultID;
        assert( getObject( 4, false ) == NULL );
        }
    defaultObjectID = 1;

    int hitID = 0;
    GridPos hitPos = {};
    standingID = 1;
    assert( resolveCrossing( false, 1, 0, &hitID, &hitPos ) == &deadly );
    assert( hitID == 1 && hitPos.x == 5 && hitPos.y == 17 );
    assert( resolveCrossing( true, 1, 0, &hitID, &hitPos ) == &deadly );

    standingID = 3;
    assert( resolveCrossing( false, 1, 1, &hitID, &hitPos ) == NULL );
    hasMovement = true;
    const int staleDestinationIDs[] = { 0, -1, 2, 3, 4 };
    for( int staleDestinationID : staleDestinationIDs ) {
        destinationID = staleDestinationID;
        assert( resolveCrossing( false, 2, 1, &hitID, &hitPos ) == NULL );
        }
    destinationID = 1;
    assert( resolveCrossing( true, 1, 0, &hitID, &hitPos ) == NULL );
    assert( resolveCrossing( false, 2, 1, &hitID, &hitPos ) == &deadly );
    assert( hitID == 1 && hitPos.x == 9 && hitPos.y == 17 );
    puts( "PASS: object bounds, default fallback, and stationary/moving hazards" );
    }
