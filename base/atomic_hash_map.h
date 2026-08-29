#pragma once

#include <atomic>
#include <bit>
#include <cstddef>
#include <concepts>
#include <cstdint>
#include <memory>
#include <ranges>
#include <system_error>
#include <utility>

namespace cyber {
namespace base {

  /**
   * @brief Constraint for keys supported by AtomicHashMap.
   *
   * Keys are partitioned with their low bits, so TableSize must be a non-zero
   * power of two. This requirement allows the modulo operation to be replaced
   * by a mask.
   */
  template<typename K, std::size_t TableSize>
  concept ValidAtomicHashMapKey =
    std::integral<K> && std::has_single_bit(TableSize);

  /**
   * @brief Fixed-capacity concurrent hash map backed by atomic linked lists.
   *
   * Each table slot owns a Bucket containing an ordered, singly linked list.
   * Nodes are published with release stores and discovered with acquire loads.
   * Existing key/value nodes are never removed until the map is destroyed;
   * Set(K, ...) updates a value by atomically replacing its value pointer.
   *
   * Concurrency contract:
   * - Concurrent Set calls are supported by CAS retry loops.
   * - Has may run concurrently with insertion and value replacement.
   * - Operations must not run concurrently with destruction of the map.
   *
   * @warning Concurrent Get and Set for the same key are not safe.
   *
   * Set replaces the value pointer and immediately deletes the previous V.
   * Get may load the previous pointer before that replacement and dereference
   * it after the delete, causing a heap-use-after-free. This also applies to
   * Get(K, V*): copying through the returned pointer limits, but does not
   * eliminate, the race window.
   *
   * Until a value reclamation mechanism such as hazard pointers, epochs, RCU,
   * or reference-counted ownership is added, callers must synchronize Get and
   * value replacement for the same key externally.
   *
   * This behavior is inherited from the upstream CyberRT implementation. Its
   * concurrency test waits for all writer threads to finish before invoking
   * Get, so that test does not exercise this unsupported interleaving.
   *
   * @tparam K Integral key type.
   * @tparam V Stored value type.
   * @tparam TableSize Number of buckets; must be a power of two.
   */
  template<typename K, typename V, std::size_t TableSize = 128>
    requires ValidAtomicHashMapKey<K, TableSize>
  class AtomicHashMap {
    public:
      /**
       * @brief Constructs an empty map and precomputes the bucket mask.
       */
      AtomicHashMap() : capacity_(TableSize), mode_num_(capacity_ - 1) {}

      /**
       * @brief Buckets and node addresses must remain stable for concurrent
       * readers, so the map is intentionally non-copyable.
       */
      AtomicHashMap(const AtomicHashMap& other) = delete;
      AtomicHashMap& operator=(const AtomicHashMap& other) = delete;

      /**
       * @brief Checks whether key is present.
       * @return true if key exists in its bucket, false otherwise.
       *
       * This operation is safe while other threads insert new nodes or replace
       * values because node lifetime extends to map destruction.
       */
      bool Has(K key) {
        uint64_t index = key & mode_num_;
        return table_[index].Has(key);
      }

      /**
       * @brief Obtains a non-owning pointer to the current value.
       *
       * @param[out] value Receives the internal value pointer when found.
       * @return true if key exists, false otherwise.
       *
       * @warning The returned pointer is valid only while no concurrent Set
       * updates the same key. A successful update deletes the previous value.
       */
      bool Get(K key, V** value) {
        uint64_t index = key & mode_num_;
        return table_[index].Get(key, value);
      }

      /**
       * @brief Copies the current value into caller-owned storage.
       *
       * @warning The pointer load and subsequent copy are not an atomic
       * lifetime operation. Concurrent Set for the same key can delete the
       * source object between those two steps. See the class-level warning.
       */
      bool Get(K key, V *value) {
        uint64_t index = key & mode_num_;
        V *val = nullptr;
        bool res = table_[index].Get(key, &val);
        if (res) {
          *value = *val;
        }
        return res;
      }

      /**
       * @brief Inserts key or resets an existing value to V().
       *
       * This is an upsert operation. V must be default-constructible.
       */
      void Set(K key) {
        uint64_t index = key & mode_num_;
        table_[index].Insert(key);
      }

      /**
       * @brief Inserts key with a copied value or replaces its current value.
       *
       * This is an upsert operation. V must be copy-constructible.
       */
      void Set(K key, const V &value) {
        uint64_t index = key & mode_num_;
        table_[index].Insert(key, value);
      }

      /**
       * @brief Inserts key with a movable value or replaces its current value.
       *
       * The existing-value path moves from value. The new-node path currently
       * passes the named rvalue reference as an lvalue to Entry, so that path
       * still requires V to be copy-constructible.
       */
      void Set(K key, V &&value) {
        uint64_t index = key & mode_num_;
        table_[index].Insert(key, std::forward<V>(value));
      }

    private:
      /**
       * @brief One node in a Bucket.
       *
       * The default-constructed form is used as the bucket sentinel. Real
       * entries keep key immutable after publication and own the current value
       * through value_ptr. Atomic pointers make node publication and value
       * replacement observable without torn pointer reads.
       */
      struct Entry {
        Entry() {}
        explicit Entry(K key) : key(key) {
          value_ptr.store(new V(), std::memory_order_release);
        }
        Entry(K key, const V& value) : key(key) {
          value_ptr.store(new V(value), std::memory_order_release);
        }
        Entry(K key, V&& value) : key(key) {
          value_ptr.store(new V(std::forward<V>(value)), std::memory_order_release);
        }

        /**
         * @brief Releases the value currently owned by this entry.
         *
         * Destruction must not overlap with concurrent readers.
         */
        ~Entry() { delete value_ptr.load(std::memory_order_acquire); }

        // The key is immutable after the entry is published.
        K key = 0;

        // Borrowed by callers through Get; lifetime is not reference-counted.
        std::atomic<V*> value_ptr = { nullptr };

        // Release publication and acquire traversal protect node construction.
        std::atomic<Entry*> next = { nullptr };
      };

      /**
       * @brief Ordered collision bucket with a sentinel head node.
       *
       * Entries are ordered by key and are never removed individually. The
       * destructor assumes all concurrent operations have already stopped.
       */
      class Bucket {
        public:
          Bucket() : head_(std::make_unique<Entry>()) {}
          ~Bucket() {
            Entry* node = head_->next.load(std::memory_order_acquire);
            while(node != nullptr) {
              auto tmp = node->next.load(std::memory_order_acquire);
              delete node;
              node = tmp;
            }
          }

          bool Has(K key) {
            Entry* target = head_->next.load(std::memory_order_acquire);
            while(target != nullptr) {
              if(target->key < key) {
                target = target->next.load(std::memory_order_acquire);
                continue;
              } else {
                return target->key == key;
              }
            }
            return false;
          }

          /**
           * @brief Finds key or the position at which it should be inserted.
           *
           * @param[out] prev_ptr Predecessor of target_ptr.
           * @param[out] target_ptr Matching node, first greater node, or null.
           * @return true if key exists, false otherwise.
           *
           * The output pointers describe one traversal and are not stable if
           * future node-removal support is added.
           */
          bool Find(K key, Entry** prev_ptr, Entry** target_ptr) {
            Entry* prev = head_.get();
            Entry* target = head_->next.load(std::memory_order_acquire);
            while(target != nullptr) {
              if(target->key == key) {
                *prev_ptr = prev;
                *target_ptr = target;
                return true;
              } else if(target->key > key) {
                *prev_ptr = prev;
                *target_ptr = target;
                return false;
              } else {
                prev = target;
                target = target->next.load(std::memory_order_acquire);
              }
            }
            *prev_ptr = prev;
            *target_ptr = nullptr;
            return false;
          }

          /**
           * @brief Inserts a copied value or replaces an existing value.
           *
           * The CAS makes node publication and value replacement linearizable
           * with respect to other Set calls. A failed CAS restarts the search,
           * which also handles a concurrent insertion of the same key.
           *
           * @warning Deleting old_val_ptr is unsafe if another thread is using
           * a pointer returned by Get for the same key.
           */
          void Insert(K key, const V& value) {
            Entry* prev = nullptr;
            Entry* target = nullptr;
            Entry* new_entry = nullptr;
            V* new_value = nullptr;
            while(true) {
              if(Find(key, &prev, &target)) {
                // key exists, update value
                if(!new_value) {
                  new_value = new V(value);
                }
                auto old_val_ptr = target->value_ptr.load(std::memory_order_acquire);
                if(target->value_ptr.compare_exchange_strong(old_val_ptr, new_value, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                  delete  old_val_ptr;
                  if(new_entry) {
                    delete new_entry;
                    new_entry = nullptr;
                  }
                  return;
                }
                continue;
              } else {
                if(!new_entry) {
                  new_entry = new Entry(key, value);
                }
                new_entry->next.store(target, std::memory_order_release);
                if(prev->next.compare_exchange_strong(target, new_entry, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                  if(new_value) {
                    delete new_value;
                    new_value = nullptr;
                  }
                  return;
                }
              }
            }
          }

          /**
           * @brief Inserts a moved value or replaces an existing value.
           *
           * @warning See Insert(K, const V&): the existing upstream design
           * deletes the previous value without a reader lifetime protocol.
           */
          void Insert(K key, V &&value) {
            Entry *prev = nullptr;
            Entry *target = nullptr;
            Entry *new_entry = nullptr;
            V *new_value = nullptr;
            while (true) {
              if (Find(key, &prev, &target)) {
                // key exists, update value
                if (!new_value) {
                  new_value = new V(std::forward<V>(value));
                }
                auto old_val_ptr = target->value_ptr.load(std::memory_order_acquire);
                if (target->value_ptr.compare_exchange_strong(
                        old_val_ptr, new_value, std::memory_order_acq_rel,
                        std::memory_order_relaxed)) {
                  delete old_val_ptr;
                  if (new_entry) {
                    delete new_entry;
                    new_entry = nullptr;
                  }
                  return;
                }
                continue;
              } else {
                if (!new_entry) {
                  new_entry = new Entry(key, value);
                }
                new_entry->next.store(target, std::memory_order_release);
                if (prev->next.compare_exchange_strong(target, new_entry,
                                                      std::memory_order_acq_rel,
                                                      std::memory_order_relaxed)) {
                  // Insert success
                  if (new_value) {
                    delete new_value;
                    new_value = nullptr;
                  }
                  return;
                }
                // another entry has been inserted, retry
              }
            }
          }

          /**
           * @brief Inserts a default-constructed value or resets an existing
           * value to V().
           *
           * @warning See Insert(K, const V&): the existing upstream design
           * deletes the previous value without a reader lifetime protocol.
           */
          void Insert(K key) {
            Entry *prev = nullptr;
            Entry *target = nullptr;
            Entry *new_entry = nullptr;
            V *new_value = nullptr;
            while (true) {
              if (Find(key, &prev, &target)) {
                // key exists, update value
                if (!new_value) {
                  new_value = new V();
                }
                auto old_val_ptr = target->value_ptr.load(std::memory_order_acquire);
                if (target->value_ptr.compare_exchange_strong(
                        old_val_ptr, new_value, std::memory_order_acq_rel,
                        std::memory_order_relaxed)) {
                  delete old_val_ptr;
                  if (new_entry) {
                    delete new_entry;
                    new_entry = nullptr;
                  }
                  return;
                }
                continue;
              } else {
                if (!new_entry) {
                  new_entry = new Entry(key);
                }
                new_entry->next.store(target, std::memory_order_release);
                if (prev->next.compare_exchange_strong(target, new_entry,
                                                      std::memory_order_acq_rel,
                                                      std::memory_order_relaxed)) {
                  // Insert success
                  if (new_value) {
                    delete new_value;
                    new_value = nullptr;
                  }
                  return;
                }
                // another entry has been inserted, retry
              }
            }
          }

          /**
           * @brief Loads the internal value pointer for key.
           *
           * @warning The returned pointer is non-owning. Its target may be
           * deleted by a concurrent Set for the same key.
           */
          bool Get(K key, V **value) {
            Entry *prev = nullptr;
            Entry *target = nullptr;
            if (Find(key, &prev, &target)) {
              *value = target->value_ptr.load(std::memory_order_acquire);
              return true;
            }
            return false;
          }

          std::unique_ptr<Entry> head_;
      };

    private:
      // Number of buckets. Kept as state to mirror the upstream API contract.
      Bucket table_[TableSize];

      // capacity_ is TableSize; mode_num_ is capacity_ - 1.
      uint64_t capacity_;
      uint64_t mode_num_;

  };

}  // namespace base
}  // namespace cyber
