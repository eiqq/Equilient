#pragma once
// 메뉴 칸은 플레이어의 보관함을 가리키기도 한다. 열고 닫아도 인벤토리는 하나다.
#include "connection.h"
#include "item_codec.h"

#include <functional>

namespace mc {

class Entities;

class Inventory {
public:
    using Send = std::function<void(int, const Writer&)>;
    enum Action { Pickup, QuickMove, Swap, Clone, Throw, QuickCraft, PickupAll };
    enum class Feedback { Insert, InsertFail, RemoveOne, EnableSlot, DisableSlot };

    explicit Inventory(const Registries& reg, const std::filesystem::path& data = "data");
    static Nbt storedItem(const ItemStack& stack);
    static bool same(const ItemStack& a, const ItemStack& b);  // 개수까지
    void handle(const Packet& packet, const Entities* entities = nullptr);  // 탈것을 열 때 엔티티가 필요하다
    void tick();
    bool canDropCreative() const { return dropSpam < 1280; }
    void droppedCreative() { dropSpam += 20; }

    int selected() const { return hotbar; }
    ItemStack& item(int index) { return items.at(index); }  // 0..8 단축, 36..39 갑옷, 40 보조 손
    const ItemStack& item(int index) const { return items.at(index); }
    ItemStack& hand(int h = 0) { return item(h ? 40 : hotbar); }
    const ItemStack& hand(int h = 0) const { return item(h ? 40 : hotbar); }
    template<class Test> bool anyEquipped(Test test) const {
        static constexpr const char* slots[] = {"mainhand", "feet", "legs", "chest", "head", "offhand", "body", "saddle"};
        for (int i = 0; i < 8; ++i) {
            const ItemStack& stack = i ? item(35 + i) : hand();
            if (stack.empty() || !test(stack)) continue;
            const Nbt* eq = stack.component("minecraft:equippable");
            if (eq && eq->string("slot") == slots[i]) return true;
        }
        return false;
    }
    void setEquipment(const std::string& slot, const ItemStack& stack);
    void select(int index);
    void sync(const Send& send);
    bool drop(const Send& send, bool all);  // true 면 주 손을 흔든다
    void putBack(ItemStack stack);  // 사용하고 남은 아이템을 인벤토리에 넣는다
    void swap(const Send& send);
    void pickBlock(const Send& send, int x, int y, int z, bool includeData);
    void pickEntity(const Send& send, int id, bool includeData);
    void cooldown(const ItemStack& stack, int ticks);
    float cooldownPercent(const ItemStack& stack, float partial = 0) const;
    bool cooling(const ItemStack& stack) const { return cooldownPercent(stack) > 0; }
    std::pair<int, int> cooldownTicks(const ItemStack& stack) const;  // 남은 틱과 처음의 틱. 바로 쓸 수 있으면 0, 0

    bool recipeAccepts(const std::string& key, int itemId) const;
    void open(int id, const std::string& name);
    bool openMount(int id, int columns, int entityType);
    bool openedMount() const { return mountOpened; }
    void close(const Send& send);
    int containerId() const { return screen.id; }
    int playerIndex(int slot) const;
    int stateId() const { return menu().state; }
    const std::string& type() const { return menu().type; }
    const Nbt& title() const { return menu().title; }
    int size() const { return int(menu().slots.size()); }
    int data(int index) const;
    ItemStack& slot(int index) { return at(menu(), index); }
    const ItemStack& slot(int index) const;
    ItemStack& carried() { return menu().cursor; }
    const ItemStack& carried() const { return menu().cursor; }
    void click(const Send& send, int index, int button, int action, int gameMode);
    std::function<void(Feedback)> feedback;
    std::function<void(const ItemStack&)> onGetItem;
    std::function<void()> performed;  // 옮긴 다음, 서버에 알리기 전 (칸을 지켜보는 화면: 모루)
    void selectBundle(const Send& send, int index, int selection);
    struct Offer {
        ItemStack price[2], result;
        std::set<std::string> required[2];
        int uses = 0, maxUses = 0, xp = 0;
    };
    struct Merchant {
        std::vector<Offer> offers;
        int level = 0, xp = 0, futureXp = 0, active = -1, hint = 0;
        bool progress = false, restock = false;
    };
    const Merchant& merchant() const { return screen.trader; }
    void selectTrade(const Send& send, int index);

private:
    struct Rule {
        int playerSlot = -1, limit = 0;
        bool takeAll = false, drag = false, any = false;
        std::set<int> allowed;
    };
    struct Definition {
        std::vector<Rule> rules;
        std::set<int> quickInput;
        int storage = -1, end = -1;
    };
    struct Menu {
        int id = 0, state = 0, drag = -1;
        std::string type;
        Nbt title;
        std::vector<ItemStack> slots;
        ItemStack cursor;
        std::map<int, int> values;
        std::set<int> targets;
        Merchant trader;
        int bundleSlot = -1, bundleIndex = -1;
        int repairCount = 0;
        bool renameOnly = false;
        std::vector<std::string> patterns;
        int mountType = -1, lockedEquipment = 0;
    };
    struct Timer { int end, duration; };

    const Registries& reg;
    std::map<std::string, Definition> definitions;
    Definition mount;
    std::map<int, std::pair<int, int>> remainders;
    Menu player, screen;
    std::array<ItemStack, 43> items;
    int hotbar = 0, sent = 0, level = 0, ticksElapsed = 0;
    int dropSpam = 0;
    bool mountOpened = false;
    bool infinite = false;
    std::map<std::string, Timer> cooldowns;
    std::map<std::string, std::set<int>> recipeSets;
    friend struct InteractionCheck;

    Menu& menu() { return screen.id ? screen : player; }
    const Menu& menu() const { return screen.id ? screen : player; }
    const Definition& layout() const { return menu().mountType >= 0 ? mount : definitions.at(type()); }
    ItemStack& at(Menu& target, int index);
    void recipes(Reader& reader);
    void readOffers(Reader& r);
    void updateTrade();
    bool canTrade() const;
    void takeTrade();
    void updateAnvil();
    void updateLoom();
    void update(int index, const std::string& oldItem);
    bool accepts(int index, const ItemStack& stack) const;
    int capacity(int index, const ItemStack& stack) const;
    bool canTake(int index, bool creative) const;
    void onTake(int index, bool creative);
    bool moveStack(int index, int start, int stop, bool reverse = false);
    bool quickMove(int index);
    void perform(int index, int button, int action, bool creative);
};

}  // namespace mc
