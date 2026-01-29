#include <unistd.h>
#include <stdexcept>
#include <cstring>
#include <cstddef>
#include <cstdint>
#include <sys/mman.h>
#include <math.h>
using namespace std;

// Constants

constexpr int MAX_ORDER = 10;
constexpr int NUM_OF_ORDERS = 11;
constexpr int MIN_BLOCK_SIZE = 128;
constexpr int KB_SIZE = 1024;
constexpr int MAX_BLOCK_SIZE = MIN_BLOCK_SIZE * KB_SIZE;
constexpr int NUM_OF_BLOCKS = 32;
constexpr int REQUEST_LIMIT = 100000000;
constexpr int SIZE_2MB = 2 * 1024 * KB_SIZE;
constexpr int SIZE_4MB = 2 * SIZE_2MB;

// Forward declarations
struct MallocMetadata;

// Mandatory functions
void *smalloc(size_t size);
void *smalloc_internal(size_t size, bool alloc_huge = false, bool is_calloc = false);
void *scalloc(size_t num, size_t size);
void sfree(void *p);
void *srealloc(void *oldp, size_t size);
size_t _num_free_blocks();
size_t _num_free_bytes();
size_t _num_allocated_blocks();
size_t _num_allocated_bytes();
size_t _num_meta_data_bytes();
size_t _size_meta_data();

// helpers
int findOrder(size_t size); // calculates the order (power of 2) for a given block size
MallocMetadata* getBuddyAddressByMetadata(MallocMetadata* metadata); // returns the buddy block address for a given metadata block
void* getBuddyAddressBySize(MallocMetadata* metadata, size_t size); // returns the buddy block address using explicit size
void* splitBlock(MallocMetadata* block, int highOrder, int order); // recursively splits a block from highOrder down to target order
MallocMetadata* mergeBlocks(MallocMetadata* block, MallocMetadata* buddy); // merges two buddy blocks into one larger block
bool canAllocateUsingMerge(MallocMetadata* oldp, size_t order); // checks if we can satisfy allocation by merging buddy blocks
bool firstAllocation(); // initializes the heap by allocating 32 blocks of 128KB on first smalloc call
//change from malloc_3
void* mmapAllocation(size_t size, bool alloc_huge); // allocates large blocks (>128KB) using mmap instead of sbrk



// data structs
enum BlockAllocationType {
    NOT_ALLOCATED,
    NORMAL_ALLOCATION,
    MMAP_ALLOCATION
};

struct MallocMetadata {
    size_t size;
    bool is_free;
    MallocMetadata *next;
    MallocMetadata *prev;
    BlockAllocationType allocationType;
};

class AllocationStats {
private:
    size_t numOfBlocks = 0;
    size_t numOfBytes = 0;

public:
    void addBlock() {
        numOfBlocks++;
    }

    void addMultipleBlocks(size_t blocks) {
        numOfBlocks += blocks;
    }

    void removeBlock() {
        if (numOfBlocks != 0) {
            numOfBlocks--;
        }
    }

    void addBytes(size_t size) {
        numOfBytes += size;
    }

    void removeBytes(size_t size) {
        if (numOfBytes - size >= 0) {
            numOfBytes -= size;
        }
    }

    size_t getNumOfBlocks() {
        return numOfBlocks;
    }

    size_t getNumOfBytes() {
        return numOfBytes;
    }

};

class MetadataList {
private:
    MallocMetadata *m_head;
    MallocMetadata *m_tail;
    size_t m_num_of_blocks = 0;
    size_t m_num_of_bytes = 0;

    // expects non-void pointer
    void defineAllocationType(MallocMetadata *metadata) {
        if (metadata->size >= MAX_BLOCK_SIZE) {
            metadata->allocationType = MMAP_ALLOCATION;
        } else {
            metadata->allocationType = NORMAL_ALLOCATION;
        }
    }

public:
    MetadataList() : m_head(NULL), m_tail(NULL) {}

    void addMetadata(MallocMetadata *metadata) {
        if (!metadata) return;    

        defineAllocationType(metadata);
        m_num_of_bytes+=metadata->size;
        m_num_of_blocks++;     

        if (!m_head) {
            metadata->next = nullptr;
            metadata->prev = nullptr;
            m_head = metadata;
            m_tail = metadata;
            return;
        }

        if (metadata < m_head) {
            metadata->next = m_head;
            metadata->prev = nullptr;
            m_head->prev = metadata;
            m_head = metadata;
            return;
        }

        if (metadata > m_tail) {
            m_tail->next = metadata;
            metadata->prev = m_tail;
            metadata->next = nullptr;
            m_tail = metadata;
            return;
        }

        //if we got here we need to find where is right place to insert metaData in the list
        MallocMetadata *current = m_head;

        while (current) {
            if (metadata == current) {
                metadata->allocationType = NOT_ALLOCATED;
                m_num_of_bytes -= metadata->size;
                m_num_of_blocks--;   
                return;
            }

            if (metadata < current) {
                metadata->next = current;
                metadata->prev = current->prev;
                if (current->prev) {
                    current->prev->next = metadata;
                }
                current->prev = metadata;
                return;
            }

            current = current->next;
        }
    }

    void removeMetadata(MallocMetadata *metadata) {
        if (!metadata || !this->findMetadata(metadata)) {
            return;
        }
        m_num_of_bytes -= metadata->size;
        m_num_of_blocks--;

        if (metadata->prev) {
            metadata->prev->next = metadata->next;
        }
        if (metadata->next) {
            metadata->next->prev = metadata->prev;
        }
        if (metadata == m_head) {
            m_head = metadata->next;
        }
        if (metadata == m_tail) {
            m_tail = metadata->prev;
        }
        
        metadata->next = nullptr;
        metadata->prev = nullptr;
    }

    bool findMetadata(MallocMetadata *metadata) {
        if (!metadata) return false;

        MallocMetadata *current = m_head;
        while (current) {
            if (current == metadata) {
                return true;
            }
            current = current->next;
        }
        return false;
    }

    bool isEmpty(){
        return (m_head == NULL);
    }

    MallocMetadata *getHead() {
        return m_head;
    }

    size_t getNumOfBlocks() {
        return m_num_of_blocks;
    }

    size_t getNumOfBytes() {
        return m_num_of_bytes;
    }
};

// globals
MetadataList freeBlocks[NUM_OF_ORDERS];
MetadataList mmapAllocatedBlocks;
AllocationStats allocationStats;
bool firstSmalloc = true;

void *smalloc(size_t size) {
    return smalloc_internal(size, false, false);
}

// Public methods
void* smalloc_internal(size_t size, bool alloc_huge , bool is_calloc) {
    if (firstSmalloc) {
        if (!firstAllocation()) {
            return NULL;
        }
    }
    
    if (size == 0 || size > REQUEST_LIMIT) {
        return NULL;
    }
    if (is_calloc) {
            return mmapAllocation(size, alloc_huge);
    } else {
        //choose huge page or not
        if (size + _size_meta_data() >= SIZE_4MB ) {
            return mmapAllocation(size, true);
        }
        if (size + _size_meta_data() >= MAX_BLOCK_SIZE) {
            return mmapAllocation(size, false);
        }
    }
    //blocks are enough
    int requestedOrder = findOrder(size);

    for (int currentOrder = requestedOrder; currentOrder <= MAX_ORDER; currentOrder++) {
        if (!freeBlocks[currentOrder].isEmpty()) {
            MallocMetadata* block = freeBlocks[currentOrder].getHead();
            freeBlocks[currentOrder].removeMetadata(block);
            if (currentOrder == requestedOrder) {
                block->is_free = false;
                return (void*) ((char *) block + _size_meta_data());
            }
            return splitBlock(block, currentOrder, requestedOrder);
        }
    }

    return NULL;
}

void *scalloc(size_t num, size_t size) {
    size_t realSize = num * size;
    void *block = NULL;
    if (size > SIZE_2MB) {
        block = smalloc_internal(size, true, true);
    }else{
        block = smalloc_internal(realSize, false, true);
    }
    // smalloc checks for us if the arguments are problematic
    // if realSize = 0 then one of the arguments is 0
    if (!block) {
        return NULL;
    }
    memset(block, 0, realSize);
    return block;
}

void sfree(void* p){
    if (p == NULL) {
        return;
    } 
        
    MallocMetadata* metadataPtr = (MallocMetadata*)( ((char*)p) -  _size_meta_data());
    
    if (metadataPtr->is_free) {
        return;
    }

    switch (metadataPtr->allocationType) {
        case MMAP_ALLOCATION:
            metadataPtr->is_free = true;
            allocationStats.removeBlock();
            allocationStats.removeBytes(metadataPtr->size);
            mmapAllocatedBlocks.removeMetadata(metadataPtr);
            munmap((void *) metadataPtr, metadataPtr->size + _size_meta_data());
            break;

        case NORMAL_ALLOCATION: {
            int order = findOrder(metadataPtr->size);
            MallocMetadata* metaBuddy = getBuddyAddressByMetadata(metadataPtr);

            if (order == MAX_ORDER || !metaBuddy->is_free) {
                metadataPtr->is_free = true;
                freeBlocks[order].addMetadata(metadataPtr);
                return;
            }

            while(order < MAX_ORDER){
                metaBuddy = getBuddyAddressByMetadata(metadataPtr);
                if (!metaBuddy->is_free || findOrder(metaBuddy->size) != order) {
                    metadataPtr->is_free = true;
                    freeBlocks[order].addMetadata(metadataPtr);
                    break;
                }
                metadataPtr = mergeBlocks(metadataPtr, metaBuddy);
                order = findOrder(metadataPtr->size);
            }
            break;
        }
        case NOT_ALLOCATED:
            break;
    }
}

void* srealloc(void* oldp, size_t size){
    if (size == 0 || size > REQUEST_LIMIT) {
        return NULL;
    }

    // If ‘oldp’ is NULL, allocates space for ‘size’ bytes and returns a pointer to it.
    if (oldp == NULL) {
        return smalloc(size);
    }

    MallocMetadata* oldMetadata = (MallocMetadata*)( ((char*)oldp) -_size_meta_data());
    void *newp = NULL;

    switch (oldMetadata->allocationType) {
        case MMAP_ALLOCATION: {
            // If old_size == new_size, don't allocate a new block. Else, allocate an mmaped block.
            if (oldMetadata->size == size) {
                return oldp;
            }
            newp = smalloc(size);
            break;
        }
        case NORMAL_ALLOCATION: {
            // best - reuse same block
            if (size <= oldMetadata->size) {
                return oldp;
            }

            // second - try merging buddy blocks
            int requestedOrder = findOrder(size);

            if (canAllocateUsingMerge(oldMetadata, findOrder(size))) {
                MallocMetadata* mergedBlock = oldMetadata;
                while (findOrder(mergedBlock->size) < findOrder(size)) {
                    MallocMetadata* buddyAddress = getBuddyAddressByMetadata(mergedBlock);
                    mergedBlock = mergeBlocks(mergedBlock, buddyAddress);
                }
                mergedBlock->is_free = false;
                freeBlocks[requestedOrder].removeMetadata(mergedBlock);
                newp = (void*)((char*) mergedBlock + _size_meta_data());
                return newp;
            }

            // last - find new block large enough
            newp = smalloc(size);
            break;
        }
        case NOT_ALLOCATED:
            break;
    }

    if (newp) {
        memmove(newp, oldp, oldMetadata->size);
        sfree(oldp);
    }
    return newp;
}

size_t _num_free_blocks(){
    size_t numFreeBlocks = 0;
    for (int i = 0; i <= MAX_ORDER; i++) {
        numFreeBlocks += freeBlocks[i].getNumOfBlocks();
    }
    return numFreeBlocks;
}

size_t _num_free_bytes(){
    size_t numFreeBytes = 0;
    for (int i = 0; i <= MAX_ORDER; i++) {
        numFreeBytes += freeBlocks[i].getNumOfBytes();
    }
    return numFreeBytes;
}
size_t _num_allocated_bytes(){
    return allocationStats.getNumOfBytes();
}

size_t _num_allocated_blocks(){
    return allocationStats.getNumOfBlocks();
}


size_t _num_meta_data_bytes(){
    return _num_allocated_blocks() * _size_meta_data();
}

size_t _size_meta_data(){
    return sizeof(MallocMetadata);
}

bool firstAllocation() {
    size_t total_size = NUM_OF_BLOCKS * MAX_BLOCK_SIZE;
    void *currHeap = sbrk(0);
    size_t remainder = (intptr_t)currHeap % total_size; // < from total space there for O(1) extra space
    size_t needed_padding = (remainder == 0) ? 0 : (total_size - remainder);
    void* new_pb = sbrk(needed_padding + total_size);
    if (new_pb == (void *)-1) {
        return false;
    }
    size_t metaDataSize = _size_meta_data();
    void* aligned_start = (void*)((char*)new_pb + needed_padding);
    for (int i = 0; i < NUM_OF_BLOCKS; i++) {
        MallocMetadata *metaData = (MallocMetadata *)((char *)aligned_start + i * MAX_BLOCK_SIZE);

        metaData->size = MAX_BLOCK_SIZE - metaDataSize;
        metaData->is_free = true;
        metaData->next = nullptr;
        metaData->prev = nullptr;

        freeBlocks[MAX_ORDER].addMetadata(metaData);

        allocationStats.addBlock();
        allocationStats.addBytes(metaData->size);
    }
    firstSmalloc = false;
    return true;
}

void *mmapAllocation(size_t size, bool alloc_huge) {
    void *block = NULL;
    if (alloc_huge) {
        block = mmap(NULL, size+ _size_meta_data(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB, -1, 0);
    } else {
        block = mmap(NULL, size + _size_meta_data(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    }
    
    if (block == (void *)(-1)) {
        return NULL;
    }
    auto *blockMetadata = (MallocMetadata *)block;
    blockMetadata->size = size;
    blockMetadata->is_free = false;
    blockMetadata->next = nullptr;
    blockMetadata->prev = nullptr;

    mmapAllocatedBlocks.addMetadata(blockMetadata);
    allocationStats.addBlock();
    allocationStats.addBytes(size);

    return (void *)((char *)block + _size_meta_data());
}




int findOrder(size_t size) {
    for (int i = 0; i <= MAX_ORDER; ++i) {
        if (size <= (MIN_BLOCK_SIZE * (1 << i) - _size_meta_data())) {
            return i;
        }
    }
    return MAX_ORDER;
}

void *splitBlock(MallocMetadata *block, int highOrder, int order) {
    int amountOfSplits = highOrder - order;

    // decrement highOrder by one because we popped the head from its list already:
    for (highOrder = highOrder - 1; highOrder >= order; highOrder--) {
        // split the block into two blocks:
        size_t currentBlockSize = (MIN_BLOCK_SIZE << highOrder);

        MallocMetadata* blockLeftHalf = block;
        MallocMetadata* blockRightHalf = (MallocMetadata*) ((char*)block + currentBlockSize);

        blockLeftHalf->size = currentBlockSize - _size_meta_data();
        blockLeftHalf->is_free = false; // leftmost black will be the final block
        blockLeftHalf->next = NULL;
        blockLeftHalf->prev = NULL;

        blockRightHalf->size = currentBlockSize - _size_meta_data();
        blockRightHalf->is_free = true;
        freeBlocks[highOrder].addMetadata(blockRightHalf);

        block = blockLeftHalf;
    }

    allocationStats.addMultipleBlocks(static_cast<size_t>(amountOfSplits));
    allocationStats.removeBytes(static_cast<size_t>(amountOfSplits) * _size_meta_data());

    return (void*) ((char*)block + _size_meta_data());
}

MallocMetadata *mergeBlocks(MallocMetadata *block, MallocMetadata *buddy) {
    int order = findOrder(block->size);
    freeBlocks[order].removeMetadata(block);
    freeBlocks[order].removeMetadata(buddy);

    MallocMetadata *merged = (block < buddy) ? block : buddy;
    size_t currentBlockSize = block->size + _size_meta_data();
    merged->size = 2 * currentBlockSize - _size_meta_data();
    merged->is_free = true;
    merged->next = nullptr;
    merged->prev = nullptr;

    int mergeOrder = order + 1;
    freeBlocks[mergeOrder].addMetadata(merged);
    allocationStats.removeBlock();
    allocationStats.addBytes(_size_meta_data());

    return merged;
}

void* getBuddyAddressBySize(MallocMetadata* metadata, size_t size){
    uintptr_t blockAddress = (uintptr_t)metadata;
    uintptr_t buddyAddress = blockAddress ^ (uintptr_t)size; //recommended trick
    return (void*)buddyAddress;
}

MallocMetadata* getBuddyAddressByMetadata(MallocMetadata* metadata) {
    uintptr_t blockAddress = (uintptr_t)metadata;
    uintptr_t buddyAddress = blockAddress ^ (metadata->size + _size_meta_data());
    return (MallocMetadata*)buddyAddress;
}



bool canAllocateUsingMerge(MallocMetadata *oldp, size_t order) {
    MallocMetadata *blockToMerge = oldp;
    size_t mergedSize = blockToMerge->size;

    while (findOrder(mergedSize) < static_cast<int>(order)){
        MallocMetadata* buddyAddress = (MallocMetadata *) getBuddyAddressBySize(blockToMerge, mergedSize + _size_meta_data());
        if (!buddyAddress || !buddyAddress->is_free || buddyAddress->size != mergedSize) return false;

        blockToMerge = [&]() {
            if (reinterpret_cast<uintptr_t>(blockToMerge) < reinterpret_cast<uintptr_t>(buddyAddress)) {
                return blockToMerge;
            } else {
                return buddyAddress;
            }
        }();
        mergedSize += buddyAddress->size + _size_meta_data();
        if (mergedSize >= MIN_BLOCK_SIZE * pow(2, order) - _size_meta_data()) return true;
    }
    return false;
}