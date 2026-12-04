#include "serverPerformanceProbe.h"

#include "minorGems/util/SettingsManager.h"

#include <algorithm>
#include <chrono>
#include <string.h>


ServerPerformanceProbe *serverPerformanceProbe = NULL;


ServerPerformanceProbe::ServerPerformanceProbe()
    : enabled( false ),
      windowActive( false ),
      logFile( NULL ),
      intervalSeconds( 600 ),
      windowSeconds( 10 ),
      nextWindowStart( -1 ),
      windowStartWallTime( 0 ),
      windowStartMicros( 0 ),
      heatPlayers( 0 ),
      mapChunkCells( 0 ),
      mapChunkBytes( 0 ),
      networkEnqueueBytes( 0 ),
      networkPendingBytesMax( 0 ),
      playerSamples( 0 ),
      playerSum( 0 ),
      playerMin( 0 ),
      playerMax( 0 ),
      pendingConnectionsMax( 0 ),
      tutorialLoadingPlayersMax( 0 ) {

    if( SettingsManager::getIntSetting( "performanceProbeEnabled", 0 ) == 0 ) {
        return;
        }
    intervalSeconds = SettingsManager::getDoubleSetting(
        "performanceProbeIntervalSeconds", 600 );
    windowSeconds = SettingsManager::getDoubleSetting(
        "performanceProbeWindowSeconds", 10 );

    if( intervalSeconds <= 0 ) {
        intervalSeconds = 600;
        }
    if( windowSeconds <= 0 ) {
        windowSeconds = 10;
        }
    if( intervalSeconds < windowSeconds ) {
        intervalSeconds = windowSeconds;
        }

    logFile = fopen( "performanceProbe.log", "a" );
    enabled = logFile != NULL;
    }


ServerPerformanceProbe::~ServerPerformanceProbe() {
    if( logFile != NULL ) {
        fclose( logFile );
        }
    }


uint64_t ServerPerformanceProbe::nowMicros() {
    typedef std::chrono::steady_clock Clock;
    return (uint64_t)std::chrono::duration_cast<
        std::chrono::microseconds>( Clock::now().time_since_epoch() ).count();
    }


void ServerPerformanceProbe::resetWindow() {
    memset( sectionStats, 0, sizeof( sectionStats ) );
    memset( messageCounts, 0, sizeof( messageCounts ) );

    heatPlayers = 0;
    mapChunkCells = 0;
    mapChunkBytes = 0;
    networkEnqueueBytes = 0;
    networkPendingBytesMax = 0;

    playerSamples = 0;
    playerSum = 0;
    playerMin = 0;
    playerMax = 0;
    pendingConnectionsMax = 0;
    tutorialLoadingPlayersMax = 0;
    }


bool ServerPerformanceProbe::beginLoop( double inCurrentTime ) {
    if( ! enabled ) {
        return false;
        }

    if( ! windowActive &&
        ( nextWindowStart < 0 || inCurrentTime >= nextWindowStart ) ) {
        resetWindow();
        windowActive = true;
        windowStartWallTime = inCurrentTime;
        windowStartMicros = nowMicros();
        }
    return windowActive;
    }


ServerPerformanceProbe::Timer ServerPerformanceProbe::start(
    Section inSection ) {
    if( ! enabled || ! windowActive || inSection >= SECTION_COUNT ) {
        return Timer();
        }
    return Timer( inSection, nowMicros() );
    }


void ServerPerformanceProbe::finish( const Timer &inTimer ) {
    if( inTimer.startMicros == 0 ||
        inTimer.section >= SECTION_COUNT ) {
        return;
        }

    uint64_t endMicros = nowMicros();
    uint64_t elapsedMicros = endMicros >= inTimer.startMicros ?
        endMicros - inTimer.startMicros : 0;

    sectionStats[inTimer.section].calls++;
    sectionStats[inTimer.section].micros += elapsedMicros;
    sectionStats[inTimer.section].maxMicros = std::max(
        sectionStats[inTimer.section].maxMicros, elapsedMicros );
    }


void ServerPerformanceProbe::finishLoop( const Timer &inLoopTimer,
                                         double inCurrentTime ) {
    if( inLoopTimer.startMicros != 0 ) {
        finish( inLoopTimer );
        }

    if( windowActive ) {
        uint64_t elapsedMicros = nowMicros() - windowStartMicros;
        if( elapsedMicros >= (uint64_t)( windowSeconds * 1000000.0 ) ) {
            finishWindow( inCurrentTime );
            }
        }
    }


void ServerPerformanceProbe::finishWindow( double inCurrentTime ) {
    if( ! windowActive ) {
        return;
        }

    writeWindowSummary( inCurrentTime );
    windowActive = false;
    nextWindowStart = windowStartWallTime + intervalSeconds;
    if( nextWindowStart <= inCurrentTime ) {
        nextWindowStart = inCurrentTime + intervalSeconds;
        }
    }


void ServerPerformanceProbe::recordPlayers(
    int inPlayers, int inPendingConnections,
    int inTutorialLoadingPlayers ) {
    if( ! isActive() ) {
        return;
        }

    playerSamples++;
    playerSum += (uint64_t)std::max( 0, inPlayers );
    if( playerSamples == 1 ) {
        playerMin = inPlayers;
        playerMax = inPlayers;
        }
    else {
        playerMin = std::min( playerMin, inPlayers );
        playerMax = std::max( playerMax, inPlayers );
        }
    pendingConnectionsMax = std::max( pendingConnectionsMax,
                                       inPendingConnections );
    tutorialLoadingPlayersMax = std::max( tutorialLoadingPlayersMax,
                                          inTutorialLoadingPlayers );
    }


void ServerPerformanceProbe::recordMessage( MessageCategory inCategory ) {
    if( ! isActive() || inCategory >= MESSAGE_CATEGORY_COUNT ) {
        return;
        }
    messageCounts[inCategory]++;
    }


void ServerPerformanceProbe::recordHeatPlayers( int inPlayers ) {
    if( isActive() && inPlayers > 0 ) {
        heatPlayers += (uint64_t)inPlayers;
        }
    }


void ServerPerformanceProbe::recordMapChunkCells( int inCells ) {
    if( isActive() && inCells > 0 ) {
        mapChunkCells += (uint64_t)inCells;
        }
    }


void ServerPerformanceProbe::recordMapChunkBytes( int inBytes ) {
    if( isActive() && inBytes > 0 ) {
        mapChunkBytes += (uint64_t)inBytes;
        }
    }


void ServerPerformanceProbe::recordNetworkEnqueueBytes( int inBytes ) {
    if( isActive() && inBytes > 0 ) {
        networkEnqueueBytes += (uint64_t)inBytes;
        }
    }


void ServerPerformanceProbe::recordNetworkPendingBytes( size_t inBytes ) {
    if( isActive() ) {
        networkPendingBytesMax = std::max( networkPendingBytesMax,
                                           (uint64_t)inBytes );
        }
    }


bool ServerPerformanceProbe::isActive() const {
    return enabled && windowActive;
    }


const char *ServerPerformanceProbe::getSectionName( Section inSection ) {
    static const char *names[SECTION_COUNT] = {
        "loop", "poll_wait", "message_log", "message_parse",
        "message_action", "region_scan", "written_scan", "heat_map",
        "map_chunk_send", "map_chunk_build", "map_chunk_compress",
        "network_enqueue", "network_drain", "object_survey", "language",
        "apocalypse", "monument", "food_log", "failure_log",
        "player_stats", "lineage_log", "curse_requests", "life_tokens",
        "fitness_score", "map_culling", "arc_report"
        };
    return names[inSection];
    }


const char *ServerPerformanceProbe::getMessageCategoryName(
    MessageCategory inCategory ) {
    static const char *names[MESSAGE_CATEGORY_COUNT] = {
        "move", "use", "drop", "self", "map", "say", "jump", "other",
        "unknown"
        };
    return names[inCategory];
    }


void ServerPerformanceProbe::writeWindowSummary( double inCurrentTime ) {
    if( logFile == NULL ) {
        return;
        }

    uint64_t elapsedMicros = nowMicros() - windowStartMicros;
    double playerAverage = playerSamples == 0 ? 0 :
        playerSum / (double)playerSamples;
    double loopMillis = sectionStats[LOOP].micros / 1000.0;
    double pollWaitMillis = sectionStats[POLL_WAIT].micros / 1000.0;
    double busyMillis = std::max( 0.0, loopMillis - pollWaitMillis );

    fprintf( logFile,
             "PROBE start=%.3f duration_ms=%.3f players_min=%d "
             "players_avg=%.2f players_max=%d pending_max=%d "
             "tutorial_max=%d heat_players=%llu map_cells=%llu "
             "map_bytes=%llu net_enqueue_bytes=%llu net_pending_max=%llu "
             "messages=%llu busy_ms=%.3f",
             windowStartWallTime,
             elapsedMicros / 1000.0,
             playerSamples == 0 ? 0 : playerMin,
             playerAverage,
             playerSamples == 0 ? 0 : playerMax,
             pendingConnectionsMax,
             tutorialLoadingPlayersMax,
             (unsigned long long)heatPlayers,
             (unsigned long long)mapChunkCells,
             (unsigned long long)mapChunkBytes,
             (unsigned long long)networkEnqueueBytes,
             (unsigned long long)networkPendingBytesMax,
             (unsigned long long)messageCounts[MESSAGE_MOVE] +
                 messageCounts[MESSAGE_USE] +
                 messageCounts[MESSAGE_DROP] +
                 messageCounts[MESSAGE_SELF] +
                 messageCounts[MESSAGE_MAP] +
                 messageCounts[MESSAGE_SAY] +
                 messageCounts[MESSAGE_JUMP] +
                 messageCounts[MESSAGE_OTHER] +
                 messageCounts[MESSAGE_UNKNOWN],
             busyMillis );

    for( int sectionIndex = 0; sectionIndex < SECTION_COUNT;
         sectionIndex++ ) {
        fprintf( logFile, " %s_calls=%llu %s_ms=%.3f %s_max_ms=%.3f",
                 getSectionName( (Section)sectionIndex ),
                 (unsigned long long)sectionStats[sectionIndex].calls,
                 getSectionName( (Section)sectionIndex ),
                 sectionStats[sectionIndex].micros / 1000.0,
                 getSectionName( (Section)sectionIndex ),
                 sectionStats[sectionIndex].maxMicros / 1000.0 );
        }

    for( int categoryIndex = 0;
         categoryIndex < MESSAGE_CATEGORY_COUNT; categoryIndex++ ) {
        fprintf( logFile, " msg_%s=%llu",
                 getMessageCategoryName( (MessageCategory)categoryIndex ),
                 (unsigned long long)messageCounts[categoryIndex] );
        }

    fprintf( logFile, " end=%.3f\n", inCurrentTime );
    fflush( logFile );
    }
