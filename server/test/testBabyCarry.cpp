#include <assert.h>
#include <limits.h>
#include <stdio.h>

#include "minorGems/util/SimpleVector.h"
#include "../../gameSource/GridPos.h"

typedef double timeSec_t;

struct LiveObject {
    int id;
    int holdingID;
    bool heldByOther;
    int heldByOtherID;
    timeSec_t holdingEtaDecay;
    bool heldOriginValid;
    int heldOriginX, heldOriginY, heldTransitionSourceID;
    bool holdingFlightObject;
    int numContained;
    int *containedIDs;
    timeSec_t *containedEtaDecays;
    SimpleVector<int> *subContainedIDs;
    SimpleVector<timeSec_t> *subContainedEtaDecays;
    int xs, ys, xd, yd;
    bool posForced;
    timeSec_t foodDecrementETASeconds;
    bool fertile;
    };

struct ObjectRecord { char blocksWalking; };
static ObjectRecord blockedTile = { true };
static SimpleVector<LiveObject> players;
static int mapID;
static int warnings;

static int getMapObject( int, int ) { return mapID; }
static ObjectRecord *getObject( int id ) {
    return id == 1 ? &blockedTile : NULL;
    }
static GridPos getPlayerPos( LiveObject *player ) {
    GridPos pos = { player->xs, player->ys };
    return pos;
    }
static bool isFertileAge( LiveObject *player ) { return player->fertile; }
static timeSec_t computeFoodDecrementTimeSeconds( LiveObject * ) { return 30; }

class Time {
    public:
        static timeSec_t getCurrentTime() { return 100; }
    };

class AppLog {
    public:
        static void warningF( const char *, ... ) { warnings++; }
    };

#include "babyCarry.inc"

static void linkCarry( LiveObject *adult, LiveObject *baby ) {
    adult->holdingID = - baby->id;
    baby->heldByOther = true;
    baby->heldByOtherID = adult->id;
    baby->posForced = false;
    }

static void assertDetached( LiveObject *baby, int x, int y ) {
    assert( ! baby->heldByOther && baby->heldByOtherID == -1 );
    assert( baby->xs == x && baby->xd == x );
    assert( baby->ys == y && baby->yd == y );
    }

int main() {
    for( int id=2; id<=4; id++ ) {
        LiveObject player = {};
        player.id = id;
        players.push_back( player );
        }
    LiveObject *adult = players.getElement( 0 );
    LiveObject *baby = players.getElement( 1 );
    LiveObject *otherAdult = players.getElement( 2 );
    SimpleVector<int> updates;

    // The child was removed before the carrier's death cleanup.
    adult->holdingID = -42;
    adult->holdingEtaDecay = 10;
    adult->heldOriginValid = true;
    adult->heldOriginX = 11;
    adult->heldOriginY = 12;
    adult->heldTransitionSourceID = 13;
    adult->holdingFlightObject = true;
    adult->numContained = 1;
    adult->containedIDs = new int[1];
    adult->containedEtaDecays = new timeSec_t[1];
    adult->subContainedIDs = new SimpleVector<int>[1];
    adult->subContainedEtaDecays = new SimpleVector<timeSec_t>[1];
    releasePlayerCarryOnDeath( adult, &updates );
    assert( adult->holdingID == 0 && adult->holdingEtaDecay == 0 );
    assert( ! adult->heldOriginValid && ! adult->holdingFlightObject );
    assert( adult->heldOriginX == 0 && adult->heldOriginY == 0 );
    assert( adult->heldTransitionSourceID == -1 );
    assert( adult->numContained == 0 && adult->containedIDs == NULL );
    assert( adult->containedEtaDecays == NULL );
    assert( adult->subContainedIDs == NULL && adult->subContainedEtaDecays == NULL );
    assert( warnings == 1 && updates.size() == 1 && updates.getElementDirect( 0 ) == 0 );
    releasePlayerCarryOnDeath( adult, &updates );
    assert( warnings == 1 && updates.size() == 1 );
    handleForcedBabyDrop( NULL, &updates );

    // A stale forward link must not detach a child from its actual holder.
    linkCarry( otherAdult, baby );
    adult->holdingID = - baby->id;
    releasePlayerCarryOnDeath( adult, NULL );
    assert( adult->holdingID == 0 && getAdultHolding( baby ) == otherAdult );

    // A stale reverse link must not clear an unrelated held object.
    otherAdult->holdingID = 100;
    assert( getAdultHolding( baby ) == NULL );
    updates.deleteAll();
    handleForcedBabyDrop( baby, &updates );
    assertDetached( baby, 0, 0 );
    assert( otherAdult->holdingID == 100 && baby->posForced );
    assert( updates.size() == 1 && updates.getElementDirect( 0 ) == 1 );

    adult->xs = 5;
    adult->ys = 6;
    adult->xd = 7;
    adult->yd = 8;
    adult->fertile = true;
    linkCarry( adult, baby );
    updates.deleteAll();
    releasePlayerCarryOnDeath( adult, &updates );
    assertDetached( baby, 5, 6 );
    assert( adult->holdingID == 0 && baby->posForced );
    assert( baby->foodDecrementETASeconds == 130 );
    assert( updates.size() == 1 && updates.getElementDirect( 0 ) == 1 );

    // Forced drops on blocking or missing tiles use the carrier's destination.
    for( mapID=1; mapID<=2; mapID++ ) {
        linkCarry( adult, baby );
        releasePlayerCarryOnDeath( baby, NULL );
        assertDetached( baby, 7, 8 );
        assert( adult->holdingID == 0 && ! baby->posForced );
        }

    // Bad holding IDs and self-links are cleared without indexing the vector.
    adult->holdingID = INT_MIN;
    releasePlayerCarryOnDeath( adult, NULL );
    assert( adult->holdingID == 0 );
    linkCarry( adult, adult );
    releasePlayerCarryOnDeath( adult, NULL );
    assert( adult->holdingID == 0 && ! adult->heldByOther );

    puts( "PASS: carry cleanup, mismatched links, updates and drop positions" );
    }
