#pragma once
// 엔티티 종류표(data/entities.tsv)와 메타데이터(SynchedEntityData) 읽기. 먼저 loadItems, 그다음 loadEntityTypes 를 한 번 부른다.
#include "matrix.h"
#include "particle_codec.h"

#include <variant>

namespace mc {

struct GlobalPos { std::string dimension; Int3 pos{}; };
struct VillagerData { std::string type, profession; int level = 1; };

// 값의 모양은 코덱(serializer)이 정한다:
//   BYTE INT DIRECTION BLOCK_STATE: int / LONG: int64 / FLOAT: float / BOOLEAN: bool / ROTATIONS VECTOR3: Float3 / QUATERNION: Quat
//   STRING, 자바 enum(POSE DYE_COLOR HUMANOID_ARM ..._STATE), 레지스트리 항목(..._VARIANT): 이름 string. PAINTING_VARIANT 는 내용째 오면 Nbt
//   COMPONENT: Nbt / RESOLVABLE_PROFILE: minecraft:profile 구성요소와 같은 모양의 Nbt / OPTIONAL_LIVING_ENTITY_REFERENCE: Uuid
//   OPTIONAL_ 로 시작하는 것은 비어 있으면 monostate, 있으면 안의 값
using EntityValue = std::variant<std::monostate, bool, int, std::int64_t, float, std::string, Nbt, ItemStack, Float3, Quat, Int3, GlobalPos, Uuid, VillagerData, Particle, std::vector<Particle>>;

struct EntityDatum {
    int index = 0, serializer = 0;
    EntityValue value;
};
std::vector<EntityDatum> readEntityData(Reader& r, const Registries& reg);  // set_entity_data 의 목록 (끝 표시까지)
EntityValue readEntityValue(Reader& r, const Registries& reg, int serializer);
const std::vector<std::string>& entitySerializers();                        // 번호 -> "VECTOR3"

struct EntityField {
    std::string name;      // "Display.DATA_TRANSLATION_ID" (선언한 자바 클래스의 짧은 이름 + 칸 이름)
    int serializer = 0;
    EntityValue value;     // 처음 값
    std::string registry;  // 레지스트리 항목이면 그 레지스트리. 처음 값의 이름이 서버에 없으면 첫 항목을 쓴다
};
struct EntitySize { float width = 0, height = 0, eyeHeight = 0; };
struct EntityType {
    std::string name;                            // "minecraft:item_display"
    float width = 0, height = 0, eyeHeight = 0;  // 서 있는 어른, 배율 1. 새끼·슬라임 크기·갑옷 거치대 표시처럼 메타데이터로 달라지는 것은 빠져 있다
    int trackingRange = 0, updateInterval = 0;   // 청크, 틱 (2147483647 이면 갱신하지 않음)
    std::vector<EntityField> fields;             // 자리 = 메타데이터 번호
    std::vector<Double3> passengerPoints;        // 태운 것이 앉는 자리들. 발밑이 원점이고 yRot 0 일 때 (EntityAttachment.PASSENGER). 하나 이상 있다
    Double3 vehiclePoint{};                      // 무언가에 탔을 때 그 자리에 맞대는 점 (EntityAttachment.VEHICLE)
    std::map<std::string, EntitySize> poses;     // 서 있을 때와 크기가 다른 자세만. 이름은 Entity.DATA_POSE 의 값

    EntitySize size(const std::string& pose) const {
        const auto p = poses.find(pose);
        return p == poses.end() ? EntitySize{width, height, eyeHeight} : p->second;
    }
};
void loadEntityTypes(const std::filesystem::path& tsv, const Registries& builtin);
const EntityType& entityType(int id);     // 없는 번호면 ProtocolError
int entityField(const std::string& name);  // "Display.DATA_TRANSLATION_ID" -> 11. 이 칸을 가진 모든 종류에서 같다. 없는 이름이면 예외

std::vector<EntityValue> newEntityData(int type, const Registries& reg);  // 막 만든 엔티티의 값. 서버는 여기서 달라진 것만 보낸다
void applyEntityData(std::vector<EntityValue>& data, int type, std::vector<EntityDatum> changes);  // 코덱이 어긋나면 ProtocolError (바닐라도 접속이 끊긴다)

namespace wire {
GlobalPos globalPos(Reader& r);
}

}  // namespace mc
