#define _FILE_OFFSET_BITS 64

#include "lineardb3.h"

#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

#ifdef _WIN32
#define fseeko fseeko64
#define ftello ftello64
#endif



// shorten names for internal code
#define PageManager LINEARDB3_PageManager

#define BUCKETS_PER_PAGE LINEARDB3_BUCKETS_PER_PAGE
#define RECORDS_PER_BUCKET LINEARDB3_RECORDS_PER_BUCKET



static double maxLoadForOpenCalls = 0.5;
static char compactIndexForOpenCalls = true;

static const uint32_t fullBucketSizeBytes = sizeof( LINEARDB3_FingerprintBucket );

static const uint32_t bucketOverflowOffset =
    offsetof( LINEARDB3_FingerprintBucket, overflowIndex );
static const uint32_t bucketFileIndexOffset =
    offsetof( LINEARDB3_FingerprintBucket, fileIndex );
static const uint32_t bucketFingerprintOffset =
    offsetof( LINEARDB3_FingerprintBucket, fingerprints );


void LINEARDB3_setMaxLoad( double inMaxLoad ) {
    maxLoadForOpenCalls = inMaxLoad;
    }


void LINEARDB3_setCompactIndex( char inCompactIndex ) {
    compactIndexForOpenCalls = inCompactIndex != 0;
    }




#include "murmurhash2_64.cpp"

/*
// djb2 hash function
static uint64_t djb2( const void *inB, unsigned int inLen ) {
    uint64_t hash = 5381;
    for( unsigned int i=0; i<inLen; i++ ) {
        hash = ((hash << 5) + hash) + (uint64_t)(((const uint8_t *)inB)[i]);
        }
    return hash;
    }
*/

// function used here must have the following signature:
// static uint64_t LINEARDB3_hash( const void *inB, unsigned int inLen );
// murmur2 seems to have equal performance on real world data
// and it just feels safer than djb2, which must have done well on test
// data for a weird reson
#define LINEARDB3_hash(inB, inLen) MurmurHash64( inB, inLen, 0xb9115a39 )

// djb2 is resulting in way fewer collisions in test data
//#define LINEARDB3_hash(inB, inLen) djb2( inB, inLen )


/*
// computes 8-bit hashing using different method from LINEARDB3_hash
static uint8_t byteHash( const void *inB, unsigned int inLen ) {
    // use different seed
    uint64_t bigHash = MurmurHash64( inB, inLen, 0x202a025d );
    
    // xor all 8 bytes together
    uint8_t smallHash = bigHash & 0xFF;
    
    smallHash = smallHash ^ ( ( bigHash >> 8 ) & 0xFF );
    smallHash = smallHash ^ ( ( bigHash >> 16 ) & 0xFF );
    smallHash = smallHash ^ ( ( bigHash >> 24 ) & 0xFF );
    smallHash = smallHash ^ ( ( bigHash >> 32 ) & 0xFF );
    smallHash = smallHash ^ ( ( bigHash >> 40 ) & 0xFF );
    smallHash = smallHash ^ ( ( bigHash >> 48 ) & 0xFF );
    smallHash = smallHash ^ ( ( bigHash >> 56 ) & 0xFF );
    
    return smallHash;
    }
*/


/*
// computes 16-bit hashing using different method from LINEARDB3_hash
// hash value is > 0  (so 0 can be used to mark empty cells)
static uint16_t shortHash( const void *inB, unsigned int inLen ) {
    // use different seed
    uint64_t bigHash = MurmurHash64( inB, inLen, 0x202a025d );
    
    // xor all 2-byte chunks together
    uint16_t smallHash = bigHash & 0xFFFF;
    
    smallHash = smallHash ^ ( ( bigHash >> 16 ) & 0xFFFF );
    smallHash = smallHash ^ ( ( bigHash >> 32 ) & 0xFFFF );
    smallHash = smallHash ^ ( ( bigHash >> 48 ) & 0xFFFF );
    
    if( smallHash == 0 ) {
        smallHash = 1;
        }

    return smallHash;
    }
*/






// no bounds checking
static unsigned char *getBucket( PageManager *inPM,
                                uint32_t inBucketIndex );

static uint32_t getBucketFileIndex( const unsigned char *inBucket,
                                    int inRecordIndex );


static unsigned char *newBucketPage( const PageManager *inPM ) {
    return new unsigned char[ BUCKETS_PER_PAGE * inPM->bucketSizeBytes ]();
    }






static void initPageManager( PageManager *inPM, 
                             uint32_t inNumStartingBuckets,
                             uint8_t inCompactFingerprintBytes ) {
    inPM->numPages = 1 + inNumStartingBuckets / BUCKETS_PER_PAGE;

    inPM->bucketSizeBytes = fullBucketSizeBytes;
    if( inCompactFingerprintBytes > 0 ) {
        inPM->bucketSizeBytes = bucketFingerprintOffset +
            inCompactFingerprintBytes * LINEARDB3_RECORDS_PER_BUCKET;
        }

    inPM->pageAreaSize = 2 * inPM->numPages;
    
    inPM->pages = new unsigned char*[ inPM->pageAreaSize ]();
    
    for( uint32_t i=0; i<inPM->numPages; i++ ) {
        inPM->pages[i] = newBucketPage( inPM );
        }
    
    inPM->numBuckets = inNumStartingBuckets;

    inPM->firstEmptyBucket = 0;
    }



static void freePageManager( PageManager *inPM ) {
    for( uint32_t i=0; i<inPM->numPages; i++ ) {
        delete [] inPM->pages[i];
        }
    delete [] inPM->pages;

    inPM->pageAreaSize = 0;
    inPM->numPages = 0;
    inPM->numBuckets = 0;
    inPM->bucketSizeBytes = 0;
    }



static unsigned char *addBucket( PageManager *inPM ) {
    if( inPM->numBuckets / BUCKETS_PER_PAGE == inPM->numPages ) {
        // need to allocate a new page

        // first make sure there's room    
        if( inPM->numPages == inPM->pageAreaSize ) {
    
            // enlarge page area
            
            uint32_t oldSize = inPM->pageAreaSize;
            
            unsigned char **oldArea = inPM->pages;
            
            
            // double it
            inPM->pageAreaSize = 2 * oldSize;
            
            inPM->pages = new unsigned char*[ inPM->pageAreaSize ]();
            
            memcpy( inPM->pages, oldArea, oldSize * sizeof( *oldArea ) );
            
            delete [] oldArea;
            }
        
        // stick new page at end

        inPM->pages[ inPM->numPages ] = newBucketPage( inPM );
        
        inPM->numPages++;
        }


    // room exists, return the empty bucket at end
    unsigned char *newBucket = getBucket( inPM, inPM->numBuckets );
    
    inPM->numBuckets++;
    
    return newBucket;
    }



static unsigned char *getBucket( PageManager *inPM,
                                 uint32_t inBucketIndex ) {
    uint32_t pageNumber = inBucketIndex / BUCKETS_PER_PAGE;
    uint32_t bucketNumber = inBucketIndex % BUCKETS_PER_PAGE;
    
    return inPM->pages[ pageNumber ] +
        bucketNumber * inPM->bucketSizeBytes;
    }



static uint32_t getFirstEmptyBucketIndex( PageManager *inPM ) {
    
    uint32_t firstPage = inPM->firstEmptyBucket / BUCKETS_PER_PAGE;

    uint32_t firstBucket = inPM->firstEmptyBucket % BUCKETS_PER_PAGE;


    for( uint32_t p=firstPage; p<inPM->numPages; p++ ) {
        
        unsigned char *page = inPM->pages[p];

        for( int b=firstBucket; b<BUCKETS_PER_PAGE; b++ ) {
            
            unsigned char *bucket = page +
                b * inPM->bucketSizeBytes;

            if( getBucketFileIndex( bucket, 0 ) == 0 ) {
                uint32_t index = p * BUCKETS_PER_PAGE + b; 
                
                if( index >= inPM->numBuckets ) {
                    // off end of official list of buckets that we know
                    // about
                    // keep track of this
                    inPM->numBuckets ++;
                    }

                // ignore index 0
                if( index != 0 ) {    
                    // remember for next time
                    // to reduce how many we have to loop through next time
                    inPM->firstEmptyBucket = index;
                    
                    return index;
                    }
                
                }
            }

        // ignore first bucket index after we pass first page
        firstBucket = 0;
        }
    
    // none empty in existing pages
    // create new one off end
    uint32_t newIndex = inPM->numBuckets;
    addBucket( inPM );

    inPM->firstEmptyBucket = newIndex;
    
    return newIndex;
    }



static void markBucketEmpty( PageManager *inPM, uint32_t inBucketIndex ) {
    if( inBucketIndex < inPM->firstEmptyBucket ) {
        inPM->firstEmptyBucket = inBucketIndex;
        }
    }


static uint32_t getBucketFingerprint( uint8_t inCompactBytes,
                                      const unsigned char *inBucket,
                                      int inRecordIndex ) {
    const unsigned char *fingerprints = inBucket + bucketFingerprintOffset;
    if( inCompactBytes == 1 ) {
        return fingerprints[inRecordIndex];
        }
    if( inCompactBytes == 2 ) {
        uint16_t result;
        memcpy( &result, fingerprints + 2 * inRecordIndex, sizeof( result ) );
        return result;
        }
    uint32_t result;
    memcpy( &result, fingerprints + 4 * inRecordIndex, sizeof( result ) );
    return result;
    }


static uint32_t getBucketFileIndex( const unsigned char *inBucket,
                                    int inRecordIndex ) {
    uint32_t result;
    memcpy( &result, inBucket + bucketFileIndexOffset +
            4 * inRecordIndex, sizeof( result ) );
    return result;
    }


static void setBucketFingerprint( uint8_t inCompactBytes,
                                  unsigned char *inBucket,
                                  int inRecordIndex,
                                  uint32_t inFingerprint ) {
    unsigned char *fingerprints = inBucket + bucketFingerprintOffset;
    if( inCompactBytes == 1 ) {
        fingerprints[inRecordIndex] = (uint8_t)inFingerprint;
        }
    else if( inCompactBytes == 2 ) {
        uint16_t value = (uint16_t)inFingerprint;
        memcpy( fingerprints + 2 * inRecordIndex, &value, sizeof( value ) );
        }
    else {
        memcpy( fingerprints + 4 * inRecordIndex, &inFingerprint,
                sizeof( inFingerprint ) );
        }
    }


static void setBucketFileIndex( unsigned char *inBucket,
                                int inRecordIndex,
                                uint32_t inFileIndex ) {
    memcpy( inBucket + bucketFileIndexOffset + 4 * inRecordIndex,
            &inFileIndex, sizeof( inFileIndex ) );
    }


static uint32_t getBucketOverflowIndex( const unsigned char *inBucket ) {
    uint32_t result;
    memcpy( &result, inBucket + bucketOverflowOffset, sizeof( result ) );
    return result;
    }


static void setBucketOverflowIndex( unsigned char *inBucket,
                                    uint32_t inOverflowIndex ) {
    memcpy( inBucket + bucketOverflowOffset, &inOverflowIndex,
            sizeof( inOverflowIndex ) );
    }























static const char *magicString = "Ld2";

// Ld2 magic characters plus
// two 32-bit ints
#define LINEARDB3_HEADER_SIZE 11





// returns 0 on success, -1 on error
static int writeHeader( LINEARDB3 *inDB ) {
    if( fseeko( inDB->file, 0, SEEK_SET ) ) {
        return -1;
        }

    int numWritten;
        
    numWritten = fwrite( magicString, strlen( magicString ), 
                         1, inDB->file );
    if( numWritten != 1 ) {
        return -1;
        }


    uint32_t val32;

    val32 = inDB->keySize;
    
    numWritten = fwrite( &val32, sizeof(uint32_t), 1, inDB->file );
    if( numWritten != 1 ) {
        return -1;
        }


    val32 = inDB->valueSize;
    
    numWritten = fwrite( &val32, sizeof(uint32_t), 1, inDB->file );
    if( numWritten != 1 ) {
        return -1;
        }

    return 0;
    }



static int getRecordSizeBytes( int inKeySize, int inValueSize ) {
    return inKeySize + inValueSize;
    }


static void recomputeFingerprintMod( LINEARDB3 *inDB ) {
    inDB->fingerprintMod = inDB->hashTableSizeA;
    
    while( true ) {
        
        uint32_t newMod = inDB->fingerprintMod * 2;
        
        if( newMod <= inDB->fingerprintMod ) {
            // reached 32-bit limit
            return;
            }
        else {
            inDB->fingerprintMod = newMod;
            }
        }
    }


static void chooseCompactLayout( LINEARDB3 *inDB ) {
    inDB->compactBaseTableSize = inDB->hashTableSizeA;
    inDB->compactSplitBit = 1;
    inDB->compactFingerprintBytes = 0;

    uint32_t quotientRange = inDB->fingerprintMod / inDB->compactBaseTableSize;
    if( compactIndexForOpenCalls ) {
        if( quotientRange <= 256 ) {
            inDB->compactFingerprintBytes = 1;
            }
        else if( quotientRange <= 65536 ) {
            inDB->compactFingerprintBytes = 2;
            }
        }
    }




uint32_t LINEARDB3_getPerfectTableSize( double inMaxLoad, 
                                        uint32_t inNumRecords ) {
    
    double buckets = ceil( inNumRecords / ( inMaxLoad * RECORDS_PER_BUCKET ) );
    uint32_t minTableBuckets = buckets >= UINT32_MAX ?
        UINT32_MAX : (uint32_t)buckets;

    // even if file contains no inserted records
    // use 2 buckets minimum
    if( minTableBuckets < 2 ) {
        minTableBuckets = 2;
        }
    return minTableBuckets;
    }



// if inIgnoreDataFile (which only applies if inPut is true), we completely
// ignore the data file and don't touch it, updating the RAM hash table only,
// and assuming all unique values on collision
static int LINEARDB3_getOrPut( LINEARDB3 *inDB, const void *inKey, void *inOutValue,
                        char inPut, char inIgnoreDataFile = false );




int LINEARDB3_open(
    LINEARDB3 *inDB,
    const char *inPath,
    int inMode,
    unsigned int inHashTableStartSize,
    unsigned int inKeySize,
    unsigned int inValueSize ) {
    
    inDB->recordBuffer = NULL;
    inDB->maxOverflowDepth = 0;
#ifdef LINEARDB3_LOOKUP_STATS
    inDB->fullKeyReadCount = 0;
    inDB->falseFingerprintMatchCount = 0;
#endif

    inDB->numRecords = 0;
    
    inDB->maxLoad = maxLoadForOpenCalls;
    

    inDB->file = fopen( inPath, "r+b" );
    
    if( inDB->file == NULL ) {
        // doesn't exist yet
        inDB->file = fopen( inPath, "w+b" );
        }
    
    if( inDB->file == NULL ) {
        return 1;
        }
    
    if( inHashTableStartSize < 2 ) {
        inHashTableStartSize = 2;
        }
    
    inDB->hashTableSizeA = inHashTableStartSize;
    inDB->hashTableSizeB = inHashTableStartSize;
    
    inDB->keySize = inKeySize;
    inDB->valueSize = inValueSize;
    
    inDB->recordSizeBytes = getRecordSizeBytes( inKeySize, inValueSize );
    
    inDB->recordBuffer = new uint8_t[ inDB->recordSizeBytes ];


    recomputeFingerprintMod( inDB );
    chooseCompactLayout( inDB );

    inDB->hashTable = new PageManager;
    inDB->overflowBuckets = new PageManager;
    

    // does the file already contain a header
    
    // seek to the end to find out file size

    if( fseeko( inDB->file, 0, SEEK_END ) ) {
        return 1;
        }
    
    
    
    if( ftello( inDB->file ) < LINEARDB3_HEADER_SIZE ) {
        // file that doesn't even contain the header


        // write fresh header and hash table

        // rewrite header
    
        if( writeHeader( inDB ) != 0 ) {
            return 1;
            }
        
        inDB->lastOp = opWrite;
        
        initPageManager( inDB->hashTable, inDB->hashTableSizeA,
                         inDB->compactFingerprintBytes );
        initPageManager( inDB->overflowBuckets, 2,
                         inDB->compactFingerprintBytes );
        }
    else {
        // read header
        if( fseeko( inDB->file, 0, SEEK_SET ) ) {
            return 1;
            }
        
        
        int numRead;
        
        char magicBuffer[ 4 ];
        
        numRead = fread( magicBuffer, 3, 1, inDB->file );

        if( numRead != 1 ) {
            return 1;
            }

        magicBuffer[3] = '\0';
        
        if( strcmp( magicBuffer, magicString ) != 0 ) {
            printf( "lineardb3 magic string '%s' not found at start of  "
                    "file header in %s\n", magicString, inPath );
            return 1;
            }
        

        uint32_t val32;
        
        numRead = fread( &val32, sizeof(uint32_t), 1, inDB->file );
        
        if( numRead != 1 ) {
            return 1;
            }
        
        if( val32 != inKeySize ) {
            printf( "Requested lineardb3 key size of %u does not match "
                    "size of %u in file header in %s\n", inKeySize, val32,
                    inPath );
            return 1;
            }
        


        numRead = fread( &val32, sizeof(uint32_t), 1, inDB->file );
        
        if( numRead != 1 ) {
            return 1;
            }
        
        if( val32 != inValueSize ) {
            printf( "Requested lineardb3 value size of %u does not match "
                    "size of %u in file header in %s\n", inValueSize, val32,
                    inPath );
            return 1;
            }
        

        // got here, header matches


        // make sure hash table exists in file
        if( fseeko( inDB->file, 0, SEEK_END ) ) {
            return 1;
            }
 
        off_t fileEnd = ftello( inDB->file );
        if( fileEnd < LINEARDB3_HEADER_SIZE ) {
            return 1;
            }
        uint64_t fileSize = fileEnd;


        uint64_t numRecordsInFile = 
            ( fileSize - LINEARDB3_HEADER_SIZE ) / inDB->recordSizeBytes;
        if( numRecordsInFile > UINT32_MAX ) {
            printf( "Too many records for the lineardb3 index in %s\n", inPath );
            return 1;
            }
        
        uint64_t expectedSize =
            inDB->recordSizeBytes * numRecordsInFile + LINEARDB3_HEADER_SIZE;
        

        if( expectedSize != fileSize ) {
            
            printf( "Requested lineardb3 file %s does not contain a "
                    "whole number of %d-byte records.  "
                    "Assuming final record is garbage and truncating it.\n", 
                    inPath, inDB->recordSizeBytes );
        
            char tempPath[200];
            sprintf( tempPath, "%.190s%s", inPath, ".trunc" );

            FILE *tempFile = fopen( tempPath, "wb" );
            
            if( tempFile == NULL ) {
                printf( "Failed to open temp file %s for truncation\n",
                        tempPath );
                return 1;
                }
            
            if( fseeko( inDB->file, 0, SEEK_SET ) ) {
                return 1;
                }
            
            unsigned char headerBuffer[ LINEARDB3_HEADER_SIZE ];
            
            int numRead = fread( headerBuffer, 
                                 LINEARDB3_HEADER_SIZE, 1, inDB->file );
            
            if( numRead != 1 ) {
                printf( "Failed to read header from lineardb3 file %s\n",
                        inPath );
                return 1;
                }
            int numWritten = fwrite( headerBuffer, 
                                     LINEARDB3_HEADER_SIZE, 1, tempFile );
            
            if( numWritten != 1 ) {
                printf( "Failed to write header to temp lineardb3 "
                        "truncation file %s\n", tempPath );
                return 1;
                }
                

            for( uint64_t i=0; i<numRecordsInFile; i++ ) {
                numRead = fread( inDB->recordBuffer, 
                                 inDB->recordSizeBytes, 1, inDB->file );
            
                if( numRead != 1 ) {
                    printf( "Failed to read record from lineardb3 file %s\n",
                            inPath );
                    return 1;
                    }
                
                numWritten = fwrite( inDB->recordBuffer, 
                                     inDB->recordSizeBytes, 1, tempFile );
            
                if( numWritten != 1 ) {
                    printf( "Failed to record to temp lineardb3 "
                            "truncation file %s\n", tempPath );
                    return 1;
                    }
                }

            fclose( inDB->file );
            fclose( tempFile );
            
            if( rename( tempPath, inPath ) != 0 ) {
                printf( "Failed overwrite lineardb3 file %s with "
                        "truncation file %s\n", inPath, tempPath );
                return 1;
                }

            inDB->file = fopen( inPath, "r+b" );

            if( inDB->file == NULL ) {
                printf( "Failed to re-open lineardb3 file %s after "
                        "trunctation\n", inPath );
                return 1;
                }
            }
        
        
        // now populate hash table

        uint32_t minTableBuckets = 
            LINEARDB3_getPerfectTableSize( inDB->maxLoad,
                                           numRecordsInFile );

        
        inDB->hashTableSizeA = minTableBuckets;
        inDB->hashTableSizeB = minTableBuckets;
        
        
        recomputeFingerprintMod( inDB );
        chooseCompactLayout( inDB );

        initPageManager( inDB->hashTable, inDB->hashTableSizeA,
                         inDB->compactFingerprintBytes );
        initPageManager( inDB->overflowBuckets, 2,
                         inDB->compactFingerprintBytes );


        if( fseeko( inDB->file, LINEARDB3_HEADER_SIZE, SEEK_SET ) ) {
            return 1;
            }
        
        for( uint64_t i=0; i<numRecordsInFile; i++ ) {
            int numRead = fread( inDB->recordBuffer, 
                                 inDB->recordSizeBytes, 1, inDB->file );
            
            if( numRead != 1 ) {
                printf( "Failed to read record from lineardb3 file\n" );
                return 1;
                }

            // put only in RAM part of table
            // note that this assumes that each key in the file is unique
            // (it should be, because we generated the file on a previous run)
            int result = 
                LINEARDB3_getOrPut( inDB,
                                    &( inDB->recordBuffer[0] ),
                                    &( inDB->recordBuffer[inDB->keySize] ),
                                    true, 
                                    // ignore data file
                                    // update ram only
                                    // don't even verify keys in data file
                                    // this preserves our fread position
                                    true );
            if( result != 0 ) {
                printf( "Putting lineardb3 record in RAM hash table failed\n" );
                return 1;
                }
            }
        
        inDB->lastOp = opRead;
        }
    

    


    return 0;
    }




void LINEARDB3_close( LINEARDB3 *inDB ) {
    if( inDB->recordBuffer != NULL ) {
        delete [] inDB->recordBuffer;
        inDB->recordBuffer = NULL;
        }    


    freePageManager( inDB->hashTable );
    freePageManager( inDB->overflowBuckets );
    
    delete inDB->hashTable;
    delete inDB->overflowBuckets;
    

    if( inDB->file != NULL ) {
        fclose( inDB->file );
        inDB->file = NULL;
        }
    }








struct BucketIterator {
    unsigned char *nextBucket;
    int nextRecord;
    };


static void insertIntoBucket( LINEARDB3 *inDB, BucketIterator *inIterator,
                              uint32_t inFingerprint, uint32_t inFileIndex ) {
    if( inIterator->nextRecord == RECORDS_PER_BUCKET ) {
        uint32_t overflowIndex = getFirstEmptyBucketIndex( inDB->overflowBuckets );
        setBucketOverflowIndex( inIterator->nextBucket, overflowIndex );
        inIterator->nextBucket = getBucket( inDB->overflowBuckets, overflowIndex );
        inIterator->nextRecord = 0;
        }
    setBucketFingerprint( inDB->compactFingerprintBytes, inIterator->nextBucket,
                          inIterator->nextRecord, inFingerprint );
    setBucketFileIndex( inIterator->nextBucket, inIterator->nextRecord, inFileIndex );
    inIterator->nextRecord++;
    }


static void expandTable( LINEARDB3 *inDB ) {
    while( inDB->hashTableSizeB < inDB->fingerprintMod &&
           inDB->numRecords > (double)inDB->hashTableSizeB *
           RECORDS_PER_BUCKET * inDB->maxLoad ) {
        uint32_t splitPoint = inDB->hashTableSizeB - inDB->hashTableSizeA;
        unsigned char *oldBucket = getBucket( inDB->hashTable, splitPoint );
        BucketIterator oldIter = { oldBucket, 0 };
        BucketIterator newIter = { addBucket( inDB->hashTable ), 0 };
        inDB->hashTableSizeB++;

        unsigned char *nextBucket = oldBucket;
        while( nextBucket != NULL ) {
            unsigned char saved[ fullBucketSizeBytes ];
            memcpy( saved, nextBucket, inDB->hashTable->bucketSizeBytes );
            memset( nextBucket, 0, inDB->hashTable->bucketSizeBytes );

            for( int record=0; record<RECORDS_PER_BUCKET; record++ ) {
                uint32_t fileIndex = getBucketFileIndex( saved, record );
                if( fileIndex == 0 ) {
                    break;
                    }
                uint32_t fingerprint = getBucketFingerprint(
                    inDB->compactFingerprintBytes, saved, record );
                bool moves = inDB->compactFingerprintBytes > 0 ?
                    ( fingerprint & inDB->compactSplitBit ) != 0 :
                    ( ( fingerprint / inDB->hashTableSizeA ) & 1 ) != 0;
                insertIntoBucket( inDB, moves ? &newIter : &oldIter,
                                  fingerprint, fileIndex );
                }

            uint32_t overflowIndex = getBucketOverflowIndex( saved );
            if( overflowIndex == 0 ) {
                break;
                }
            nextBucket = getBucket( inDB->overflowBuckets, overflowIndex );
            markBucketEmpty( inDB->overflowBuckets, overflowIndex );
            }

        if( inDB->hashTableSizeB == 2 * inDB->hashTableSizeA ) {
            inDB->hashTableSizeA = inDB->hashTableSizeB;
            if( inDB->compactFingerprintBytes > 0 ) {
                inDB->compactSplitBit *= 2;
                }
            }
        }
    }


static uint32_t getBinNumber( const LINEARDB3 *inDB, const void *inKey,
                              uint32_t *outFingerprint ) {
    uint64_t hash = LINEARDB3_hash( inKey, inDB->keySize );
    uint32_t fingerprint = hash % inDB->fingerprintMod;
    if( fingerprint == 0 ) {
        hash = hash == UINT64_MAX ? hash - 1 : hash + 1;
        fingerprint = hash % inDB->fingerprintMod;
        }

    uint32_t splitPoint = inDB->hashTableSizeB - inDB->hashTableSizeA;
    if( inDB->compactFingerprintBytes == 0 ) {
        *outFingerprint = fingerprint;
        uint32_t bin = hash % inDB->hashTableSizeA;
        return bin < splitPoint ? hash % ( 2 * inDB->hashTableSizeA ) : bin;
        }

    uint32_t base = inDB->compactBaseTableSize;
    uint32_t quotient = fingerprint / base;
    uint32_t remainder = fingerprint - quotient * base;
    uint32_t splitBit = inDB->compactSplitBit;
    uint32_t bin = remainder + ( quotient & ( splitBit - 1 ) ) * base;
    *outFingerprint = quotient;
    if( bin < splitPoint && ( quotient & splitBit ) != 0 ) {
        bin += inDB->hashTableSizeA;
        }
    return bin;
    }


static uint64_t recordPosition( const LINEARDB3 *inDB, uint32_t inRecordIndex ) {
    return LINEARDB3_HEADER_SIZE + (uint64_t)inRecordIndex * inDB->recordSizeBytes;
    }


static int appendRecord( LINEARDB3 *inDB, const void *inKey, const void *inValue,
                         char inIndexOnly ) {
    if( inDB->numRecords == UINT32_MAX ) {
        return -1;
        }
    if( inIndexOnly ) {
        return 0;
        }
    off_t position = recordPosition( inDB, inDB->numRecords );
    if( inDB->lastOp == opRead || ftello( inDB->file ) != position ) {
        if( fseeko( inDB->file, 0, SEEK_END ) || ftello( inDB->file ) != position ) {
            return -1;
            }
        }
    inDB->lastOp = opWrite;
    if( fwrite( inKey, inDB->keySize, 1, inDB->file ) != 1 ||
        fwrite( inValue, inDB->valueSize, 1, inDB->file ) != 1 ) {
        return -1;
        }
    return 0;
    }


static int useCandidate( LINEARDB3 *inDB, const void *inKey, void *inOutValue,
                         char inPut, uint32_t inFileIndex ) {
    off_t position = recordPosition( inDB, inFileIndex - 1 );
    if( inDB->lastOp == opWrite || ftello( inDB->file ) != position ) {
        if( fseeko( inDB->file, position, SEEK_SET ) ) {
            return -1;
            }
        }
#ifdef LINEARDB3_LOOKUP_STATS
    inDB->fullKeyReadCount++;
#endif
    inDB->lastOp = opRead;
    if( fread( inDB->recordBuffer, inDB->keySize, 1, inDB->file ) != 1 ) {
        return -1;
        }
    if( memcmp( inDB->recordBuffer, inKey, inDB->keySize ) != 0 ) {
#ifdef LINEARDB3_LOOKUP_STATS
        inDB->falseFingerprintMatchCount++;
#endif
        return 2;
        }
    if( inPut ) {
        if( fseeko( inDB->file, 0, SEEK_CUR ) ) {
            return -1;
            }
        inDB->lastOp = opWrite;
        return fwrite( inOutValue, inDB->valueSize, 1, inDB->file ) == 1 ? 0 : -1;
        }
    return fread( inOutValue, inDB->valueSize, 1, inDB->file ) == 1 ? 0 : -1;
    }


static int LINEARDB3_getOrPut( LINEARDB3 *inDB, const void *inKey, void *inOutValue,
                              char inPut, char inIndexOnly ) {
    uint32_t fingerprint;
    uint32_t bin = getBinNumber( inDB, inKey, &fingerprint );
    unsigned char *bucket = getBucket( inDB->hashTable, bin );
    unsigned int depth = 0;
    uint8_t compactBytes = inDB->compactFingerprintBytes;

    while( true ) {
        uint32_t overflowIndex = getBucketOverflowIndex( bucket );
        if( !inIndexOnly || overflowIndex == 0 ) {
            for( int record=0; record<RECORDS_PER_BUCKET; record++ ) {
                uint32_t fileIndex = getBucketFileIndex( bucket, record );
                if( fileIndex == 0 ) {
                    if( !inPut ) {
                        return 1;
                        }
                    if( appendRecord( inDB, inKey, inOutValue, inIndexOnly ) != 0 ) {
                        return -1;
                        }
                    setBucketFingerprint( compactBytes, bucket, record, fingerprint );
                    setBucketFileIndex( bucket, record, ++inDB->numRecords );
                    return 0;
                    }
                if( !inIndexOnly &&
                    getBucketFingerprint( compactBytes, bucket, record ) == fingerprint ) {
                    int result = useCandidate( inDB, inKey, inOutValue, inPut, fileIndex );
                    if( result != 2 ) {
                        return result;
                        }
                    }
                }
            }
        if( overflowIndex == 0 ) {
            break;
            }
        bucket = getBucket( inDB->overflowBuckets, overflowIndex );
        depth++;
        if( depth > inDB->maxOverflowDepth ) {
            inDB->maxOverflowDepth = depth;
            }
        }

    if( !inPut ) {
        return 1;
        }
    if( appendRecord( inDB, inKey, inOutValue, inIndexOnly ) != 0 ) {
        return -1;
        }
    BucketIterator insertion = { bucket, RECORDS_PER_BUCKET };
    insertIntoBucket( inDB, &insertion, fingerprint, ++inDB->numRecords );
    if( depth + 1 > inDB->maxOverflowDepth ) {
        inDB->maxOverflowDepth = depth + 1;
        }
    return 0;
    }


int LINEARDB3_get( LINEARDB3 *inDB, const void *inKey, void *outValue ) {
    return LINEARDB3_getOrPut( inDB, inKey, outValue, false, false );
    }



int LINEARDB3_put( LINEARDB3 *inDB, const void *inKey, const void *inValue ) {
    int result = LINEARDB3_getOrPut( inDB, inKey, (void *)inValue, 
                                     true, false );

    if( result == 0 && inDB->numRecords > (double)inDB->hashTableSizeB *
        RECORDS_PER_BUCKET * inDB->maxLoad ) {
        expandTable( inDB );
        }
    return result;
    }



void LINEARDB3_Iterator_init( LINEARDB3 *inDB, LINEARDB3_Iterator *inDBi ) {
    inDBi->db = inDB;
    inDBi->nextRecordIndex = 0;
    }




int LINEARDB3_Iterator_next( LINEARDB3_Iterator *inDBi, 
                            void *outKey, void *outValue ) {
    LINEARDB3 *db = inDBi->db;

    
    while( true ) {        
        
        if( inDBi->nextRecordIndex >= db->numRecords ) {
            return 0;
            }


        // fseek is needed here to make iterator safe to interleave
        // with other calls
        
        // BUT, don't seek unless we have to
        // even seeking to current location has a performance hit
        
        uint64_t fileRecPos = 
            LINEARDB3_HEADER_SIZE + 
            (uint64_t)inDBi->nextRecordIndex * (uint64_t)db->recordSizeBytes;
        
                    
        if( db->lastOp == opWrite ||
            ftello( db->file ) != (off_t)fileRecPos ) {
    
            if( fseeko( db->file, fileRecPos, SEEK_SET ) ) {
                return -1;
                }
            }
        

        int numRead = fread( outKey, 
                             db->keySize, 1,
                             db->file );
        db->lastOp = opRead;
        
        if( numRead != 1 ) {
            return -1;
            }
        
        numRead = fread( outValue, 
                         db->valueSize, 1,
                         db->file );
        if( numRead != 1 ) {
            return -1;
            }
        
        inDBi->nextRecordIndex++;
        return 1;
        }
    }




unsigned int LINEARDB3_getCurrentSize( LINEARDB3 *inDB ) {
    return inDB->hashTableSizeB;
    }



unsigned int LINEARDB3_getNumRecords( LINEARDB3 *inDB ) {
    return inDB->numRecords;
    }




unsigned int LINEARDB3_getShrinkSize( LINEARDB3 *inDB,
                                      unsigned int inNewNumRecords ) {

    // perfect size to insert this many with no table expansion
    
    uint32_t minTableBuckets = 
        LINEARDB3_getPerfectTableSize( inDB->maxLoad, inNewNumRecords );

    return minTableBuckets;
    }
