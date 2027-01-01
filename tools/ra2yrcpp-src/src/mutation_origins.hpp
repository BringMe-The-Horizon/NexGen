// One original infantry can account for at most one new brute. Store
// possible origins at birth only. A unit walking later cannot claim a
// different origin by passing through another part of the blast.
struct MutationOrigins {
    std::map<int,int> occupied;
    std::map<int,std::vector<int>> evidence;
    bool bind(int product, std::vector<int> candidates) {
        if(candidates.empty() || evidence.count(product))return false;
        evidence.emplace(product,std::move(candidates));
        // Nearest free origin first. Only reassign earlier pairs if no
        // direct match is possible, preserving every previously bound UID.
        std::vector<int> queue{product};
        std::map<int,std::pair<int,int>> via;
        std::set<int> checked;
        for(size_t i=0;i<queue.size();++i) {
            const int current=queue[i];
            for(const int source:evidence.at(current)) {
                if(!checked.insert(source).second)continue;
                auto it=occupied.find(source);
                if(it!=occupied.end()) {
                    if(via.emplace(it->second,std::make_pair(current,source)).second)
                        queue.push_back(it->second);
                    continue;
                }
                int next=current,freeSlot=source;
                for(;;) {
                    occupied[freeSlot]=next;
                    if(next==product)return true;
                    const auto& prior=via.at(next);
                    next=prior.first;
                    freeSlot=prior.second;
                }
            }
        }
        evidence.erase(product);
        return false;
    }
};
