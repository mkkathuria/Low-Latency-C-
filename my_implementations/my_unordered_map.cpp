#include <iostream>
#include <list>
#include <vector>
#include <optional>

namespace my
{

    template <typename KeyType, typename ValueType>
    class UnorderedMap
    {
    private:
        using Bucket = std::list<std::pair<KeyType, ValueType>>;

        std::vector<Bucket> m_buckets;
        size_t m_size;
        float m_load_factor;

        size_t get_bucket_index(const KeyType &key) const
        {
            return std::hash<KeyType>{}(key) % m_buckets.size();
        }

        typename Bucket::const_iterator find_in_bucket(const Bucket &bucket, const KeyType &key) const
        {
            for (auto it = bucket.begin(); it != bucket.end(); it++)
            {
                if (it->first == key)
                {
                    return it;
                }
            }
            return bucket.end();
        }

        typename Bucket::iterator find_in_bucket(Bucket &bucket, const KeyType &key)
        {
            for (auto it = bucket.begin(); it != bucket.end(); it++)
            {
                if (it->first == key)
                {
                    return it;
                }
            }
            return bucket.end();
        }

        void rehash(size_t new_bucket_size)
        {
            std::vector<Bucket> new_buckets(new_bucket_size);
            for (const auto &bucket : m_buckets)
            {
                for (const auto &[k, v] : bucket)
                {
                    size_t new_index = std::hash<KeyType>{}(k) % new_bucket_size;
                    new_buckets[new_index].emplace_back(k, v);
                }
            }

            m_buckets = std::move(new_buckets);
        }

    public:
        UnorderedMap(int bucketSize = 16, float loadFactor = 0.75f) : m_buckets(bucketSize), m_load_factor(loadFactor), m_size(0)
        {
        }

        float get_load_factor() const { return static_cast<float>(m_size) / m_buckets.size(); }

        void insert(const KeyType &key, const ValueType &val)
        {
            size_t bucketIndex = get_bucket_index(key);
            auto it = find_in_bucket(m_buckets[bucketIndex], key);

            if (it != m_buckets[bucketIndex].end())
            {
                it->second = val;
            }
            else
            {
                m_buckets[bucketIndex].emplace_back(key, val);
                ++m_size;
            }

            if (get_load_factor() > m_load_factor)
            {
                rehash(2 * m_buckets.size());
            }
        }

        std::optional<ValueType> get(const KeyType &key) const
        {
            auto bucketIndex = get_bucket_index(key);
            auto it = find_in_bucket(m_buckets[bucketIndex], key);

            if (it != m_buckets[bucketIndex].end())
            {
                return it->second;
            }
            return std::nullopt;
        }

        const ValueType &operator[](const KeyType &key) const
        {
            auto bucketIndex = get_bucket_index(key);
            auto it = find_in_bucket(m_buckets[bucketIndex], key);

            if (it != m_buckets[bucketIndex].end())
            {
                return it->second;
            }
            m_buckets[bucketIndex].emplace_back(key, ValueType{});
            return std::prev(m_buckets[bucketIndex])->second;
        }

        ValueType &operator[](const KeyType &key)
        {
            auto bucketIndex = get_bucket_index(key);
            auto it = find_in_bucket(m_buckets[bucketIndex], key);

            if (it != m_buckets[bucketIndex].end())
            {
                return it->second;
            }
            m_buckets[bucketIndex].emplace_back(key, ValueType{});
            return std::prev(m_buckets[bucketIndex])->second;
        }

        bool erase(const KeyType &key)
        {
            auto bucketIndex = get_bucket_index(key);
            auto it = find_in_bucket(m_buckets[bucketIndex], key);

            if (it != m_buckets[bucketIndex].end())
            {
                m_buckets[bucketIndex].erase(it);
                --m_size;
                return true;
            }
            return false;
        }

        size_t size() const { return m_size; }
    };
}

int main()
{
    my::UnorderedMap<int, int> my_map;
    my_map.insert(2, 5);
    std::cout << my_map.get(2).value() << std::endl;
    my_map.erase(6);
    std::cout << my_map.size() << std::endl;
    my_map.erase(2);
    std::cout << my_map.size() << std::endl;
}