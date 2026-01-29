#include <unistd.h>
#include <cstring>

struct MallocMetadata {
    size_t size;
    bool is_free;
    MallocMetadata* next;
    MallocMetadata* prev;
};

MallocMetadata* head = NULL;
MallocMetadata* tail = NULL;

size_t _size_meta_data() {
    return sizeof(MallocMetadata);
}

size_t _num_allocated_blocks() {
    size_t count = 0;
    MallocMetadata* current = head;
    while (current != NULL) {
        count++;
        current = current->next;
    }
    return count;
}
size_t _num_meta_data_bytes() {
    return _size_meta_data() * _num_allocated_blocks();
}

size_t _num_allocated_bytes() {
    size_t total = 0;
    MallocMetadata* current = head;
    while (current != NULL) {
        total += current->size;
        current = current->next;
    }
    return total;
}

size_t _num_free_blocks() {
    size_t count = 0;
    MallocMetadata* current = head;
    while (current != NULL) {
        if (current->is_free) {
            count++;
        }
        current = current->next;
    }
    return count;
}
size_t _num_free_bytes() {
    size_t total = 0;
    MallocMetadata* current = head;
    while (current != NULL) {
        if (current->is_free) {
            total += current->size;
        }
        current = current->next;
    }
    return total;
}


void* smalloc(size_t size) {
    if (size < 1 || size > 100000000) {
        return NULL;
    }  
    MallocMetadata* current = head;
    while (current != NULL && (!current->is_free || current->size < size)) {
        current = current->next;
    }
    if (current == NULL) {  
    //no free block found, allocating new one at the end of the list
        MallocMetadata* new_block = (MallocMetadata*)sbrk(sizeof(MallocMetadata) + size);
        if (new_block == (void*)-1) {
            return NULL;
        }
        new_block->size = size;
        new_block->is_free = false;
        new_block->next = NULL;
        new_block->prev = tail;
        if (tail != NULL) {
            tail->next = new_block;
        }
        tail = new_block;
        if (head == NULL) {
            head = new_block;
        }
        return (void*)((char*)new_block + sizeof(MallocMetadata)); //user need to get pointer to after the metadata
    }
    else{
        //free block found, giving user with no splitting
        current->is_free = false;
        return (void*)((char*)current + sizeof(MallocMetadata)); //user need to get pointer to after the metadata
    }
    return NULL;
    
}

void sfree(void* p) {
    if (p == NULL) {
        return;
    }
    MallocMetadata* metadata = (MallocMetadata*)((intptr_t)p - sizeof(MallocMetadata));
    metadata->is_free = true;
    return;
}

void* scalloc(size_t num, size_t size){
    int real_size = num * size;
    void* p = smalloc(real_size);
    if (p == NULL) {
        return NULL;
    }
    std::memset(p, 0, real_size);
    return p;
}

void* srealloc(void* oldp, size_t size){
    if (oldp == NULL) {
        return smalloc(size);
    }
    if (size < 1 || size > 100000000) {
        return NULL;
    }
    MallocMetadata* metadata_oldp = (MallocMetadata*)((intptr_t)oldp - sizeof(MallocMetadata));
    void* newp = NULL;
    if (metadata_oldp->size >= size) {
        newp = oldp;
        std::memmove(newp, oldp, metadata_oldp->size);
        return newp;
    }
    else{
        newp = smalloc(size);
        if (newp == NULL) {
            return NULL;
        }
        std::memmove(newp, oldp, metadata_oldp->size);
        sfree(oldp);
        return newp;
    }
    return NULL;
}