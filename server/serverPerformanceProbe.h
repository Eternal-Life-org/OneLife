#ifndef SERVER_PERFORMANCE_PROBE_INCLUDED
#define SERVER_PERFORMANCE_PROBE_INCLUDED

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>


class ServerPerformanceProbe {
    public:
        enum Section {
            LOOP,
            POLL_WAIT,
            MESSAGE_LOG,
            MESSAGE_PARSE,
            MESSAGE_ACTION,
            REGION_SCAN,
            WRITTEN_SCAN,
            HEAT_MAP,
            MAP_CHUNK_SEND,
            MAP_CHUNK_BUILD,
            MAP_CHUNK_COMPRESS,
            NETWORK_ENQUEUE,
            NETWORK_DRAIN,
            OBJECT_SURVEY,
            LANGUAGE,
            APOCALYPSE,
            MONUMENT,
            FOOD_LOG,
            FAILURE_LOG,
            PLAYER_STATS,
            LINEAGE_LOG,
            CURSE_REQUESTS,
            LIFE_TOKENS,
            FITNESS_SCORE,
            MAP_CULLING,
            ARC_REPORT,
            SECTION_COUNT
            };

        enum MessageCategory {
            MESSAGE_MOVE,
            MESSAGE_USE,
            MESSAGE_DROP,
            MESSAGE_SELF,
            MESSAGE_MAP,
            MESSAGE_SAY,
            MESSAGE_JUMP,
            MESSAGE_OTHER,
            MESSAGE_UNKNOWN,
            MESSAGE_CATEGORY_COUNT
            };

        struct Timer {
            Timer()
                : section( SECTION_COUNT ), startMicros( 0 ) {}

            Timer( Section inSection, uint64_t inStartMicros )
                : section( inSection ), startMicros( inStartMicros ) {}

            Section section;
            uint64_t startMicros;
            };

        class Scope {
            public:
                Scope( ServerPerformanceProbe *inProbe,
                       Section inSection )
                    : probe( inProbe ),
                      timer( inProbe == NULL ? Timer() :
                             inProbe->start( inSection ) ) {}

                ~Scope() {
                    if( probe != NULL && timer.startMicros != 0 ) {
                        probe->finish( timer );
                        }
                    }

            private:
                ServerPerformanceProbe *probe;
                Timer timer;
            };

        ServerPerformanceProbe();
        ~ServerPerformanceProbe();

        bool beginLoop( double inCurrentTime );
        void finishLoop( const Timer &inLoopTimer, double inCurrentTime );

        Timer start( Section inSection );
        void finish( const Timer &inTimer );

        void recordPlayers( int inPlayers, int inPendingConnections,
                            int inTutorialLoadingPlayers );
        void recordMessage( MessageCategory inCategory );
        void recordHeatPlayers( int inPlayers );
        void recordMapChunkCells( int inCells );
        void recordMapChunkBytes( int inBytes );
        void recordNetworkEnqueueBytes( int inBytes );
        void recordNetworkPendingBytes( size_t inBytes );

        bool isActive() const;

    private:
        struct SectionStats {
            uint64_t calls;
            uint64_t micros;
            uint64_t maxMicros;
            };

        void resetWindow();
        void finishWindow( double inCurrentTime );
        void writeWindowSummary( double inCurrentTime );
        static uint64_t nowMicros();
        static const char *getSectionName( Section inSection );
        static const char *getMessageCategoryName(
            MessageCategory inCategory );

        bool enabled;
        bool windowActive;
        FILE *logFile;
        double intervalSeconds;
        double windowSeconds;
        double nextWindowStart;
        double windowStartWallTime;
        uint64_t windowStartMicros;

        SectionStats sectionStats[SECTION_COUNT];
        uint64_t messageCounts[MESSAGE_CATEGORY_COUNT];
        uint64_t heatPlayers;
        uint64_t mapChunkCells;
        uint64_t mapChunkBytes;
        uint64_t networkEnqueueBytes;
        uint64_t networkPendingBytesMax;

        uint64_t playerSamples;
        uint64_t playerSum;
        int playerMin;
        int playerMax;
        int pendingConnectionsMax;
        int tutorialLoadingPlayersMax;
        };


extern ServerPerformanceProbe *serverPerformanceProbe;


#endif
