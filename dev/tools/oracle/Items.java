import com.mojang.serialization.DataResult;
import com.mojang.serialization.DynamicOps;
import io.netty.buffer.ByteBuf;
import io.netty.buffer.Unpooled;
import java.lang.reflect.Field;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TreeMap;
import java.util.function.IntFunction;
import java.util.stream.Collectors;
import net.minecraft.SharedConstants;
import net.minecraft.core.Holder;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.component.DataComponentMap;
import net.minecraft.core.component.DataComponentType;
import net.minecraft.core.component.DataComponents;
import net.minecraft.core.component.TypedDataComponent;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.nbt.CompoundTag;
import net.minecraft.nbt.IntTag;
import net.minecraft.nbt.NbtOps;
import net.minecraft.nbt.StringTag;
import net.minecraft.nbt.Tag;
import net.minecraft.network.VarInt;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.server.Bootstrap;
import net.minecraft.util.StringRepresentable;
import net.minecraft.util.Unit;
import net.minecraft.world.entity.EquipmentSlot;
import net.minecraft.world.entity.EquipmentSlotGroup;
import net.minecraft.world.entity.ai.attributes.AttributeModifier;
import net.minecraft.world.entity.animal.axolotl.Axolotl;
import net.minecraft.world.entity.animal.cow.MushroomCow;
import net.minecraft.world.entity.animal.equine.Llama;
import net.minecraft.world.entity.animal.equine.Variant;
import net.minecraft.world.entity.animal.fish.Salmon;
import net.minecraft.world.entity.animal.fish.TropicalFish;
import net.minecraft.world.entity.animal.fox.Fox;
import net.minecraft.world.entity.animal.parrot.Parrot;
import net.minecraft.world.entity.animal.rabbit.Rabbit;
import net.minecraft.world.entity.decoration.painting.PaintingVariant;
import net.minecraft.world.item.BlockItem;
import net.minecraft.world.item.DyeColor;
import net.minecraft.world.item.Item;
import net.minecraft.world.item.ItemUseAnimation;
import net.minecraft.world.item.JukeboxPlayable;
import net.minecraft.world.item.JukeboxSong;
import net.minecraft.world.item.Rarity;
import net.minecraft.world.item.SwingAnimationType;
import net.minecraft.world.item.component.FireworkExplosion;
import net.minecraft.world.item.component.ItemAttributeModifiers;
import net.minecraft.world.item.component.MapPostProcessing;
import net.minecraft.world.level.block.Block;

/**
 * 아이템을 읽는 데 필요한 표를 뽑는다.  사용: Items data/item_components.tsv
 *   @이름표   표에 없는 번호일 때   번호=이름,...     (이름이면 그것, ~clamp 는 가까운 끝, ~wrap 은 나머지, ! 는 오류)
 *   !block_states   블록 상태의 개수
 *   !transient   저장되지 않는 구성요소,...
 *   *         {모든 아이템에 공통인 기본 구성요소}
 *   아이템    {공통과 다른 것}   놓는 블록
 * 칸은 탭으로 나누고, 구성요소 값은 영구 코덱이 쓰는 그대로의 SNBT 다.
 */
public class Items {
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var registries = VanillaRegistries.createWorldLookup();
        DynamicOps<Tag> ops = registries.createSerializationContext(NbtOps.INSTANCE);
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(DataComponentInitializers.PendingComponents::apply);

        List<String> out = new ArrayList<>();
        out.add("# 만든 파일: dev/tools/oracle.sh Items data/item_components.tsv   모양은 dev/tools/oracle/Items.java 의 설명을 본다");
        for (Class<?> c : List.of(Rarity.class, ItemUseAnimation.class, EquipmentSlot.class, EquipmentSlotGroup.class, AttributeModifier.Operation.class, SwingAnimationType.class,
            DyeColor.class, FireworkExplosion.Shape.class, MapPostProcessing.class, ItemAttributeModifiers.Display.Type.class, Fox.Variant.class, Salmon.Variant.class,
            Parrot.Variant.class, TropicalFish.Pattern.class, MushroomCow.Variant.class, Rabbit.Variant.class, Variant.class, Llama.Variant.class, Axolotl.Variant.class))
            out.add(names(c));
        out.add("!block_states\t" + Block.BLOCK_STATE_REGISTRY.size());
        out.add("!transient\t" + BuiltInRegistries.DATA_COMPONENT_TYPE.stream().filter(DataComponentType::isTransient).map(Items::name).collect(Collectors.joining(",")));

        Map<String, Tag> common = tags(DataComponents.COMMON_ITEM_COMPONENTS, ops);
        out.add("*\t" + compound(common));
        for (Item item : BuiltInRegistries.ITEM) {
            Map<String, Tag> own = tags(item.components(), ops);
            common.forEach((k, v) -> {
                if (!own.containsKey(k)) own.put("!" + k, new CompoundTag());
                else own.remove(k, v);
            });
            out.add(BuiltInRegistries.ITEM.getKey(item) + "\t" + compound(own) + "\t" + (item instanceof BlockItem b ? BuiltInRegistries.BLOCK.getKey(b.getBlock()) : ""));
        }
        Files.writeString(Path.of(args[0]), String.join("\n", out) + "\n");
        System.out.println("아이템 " + BuiltInRegistries.ITEM.size() + "개, 구성요소 " + BuiltInRegistries.DATA_COMPONENT_TYPE.size() + "종류, " + Files.size(Path.of(args[0])) / 1024 + "KB");
        System.exit(0);
    }

    static String name(DataComponentType<?> type) {
        return BuiltInRegistries.DATA_COMPONENT_TYPE.getKey(type).toString();
    }

    static Map<String, Tag> tags(DataComponentMap map, DynamicOps<Tag> ops) {
        Map<String, Tag> out = new TreeMap<>();
        for (TypedDataComponent<?> c : map) out.put(name(c.type()), persistent(c.type(), c.value(), ops));
        return out;
    }

    static CompoundTag compound(Map<String, Tag> tags) {
        CompoundTag out = new CompoundTag();
        tags.forEach(out::put);
        return out;
    }

    /** 구성요소 값 하나를 영구 코덱의 모양으로. 영구 코덱이 없거나 받지 않는 값은 C++ 와 약속한 모양으로 적는다. */
    @SuppressWarnings({"unchecked", "rawtypes"})
    static Tag persistent(DataComponentType type, Object value, DynamicOps<Tag> ops) {
        if (type.codec() == null) {
            if (value instanceof Unit) return new CompoundTag();
            return value instanceof Integer i ? IntTag.valueOf(i) : StringTag.valueOf(name((Enum<?>)value));
        }
        // 레지스트리에 없는 노래와 그림은 통신으로는 내용째 오지만 영구 코덱은 이름만 받는다. 내용의 코덱으로 적는다
        if (value instanceof JukeboxPlayable p && p.song().kind() == Holder.Kind.DIRECT) return JukeboxSong.DIRECT_CODEC.encodeStart(ops, p.song().value()).getOrThrow();
        if (value instanceof Holder h && h.kind() == Holder.Kind.DIRECT && h.value() instanceof PaintingVariant v) return PaintingVariant.DIRECT_CODEC.encodeStart(ops, v).getOrThrow();
        return ((DataResult<Tag>)type.codec().encodeStart(ops, value)).getOrThrow();
    }

    static String name(Enum<?> e) {
        return e instanceof StringRepresentable s ? s.getSerializedName() : e.name().toLowerCase(Locale.ROOT);
    }

    /** 통신 번호와 이름. 표에 없는 번호를 어떻게 하는지는 실제로 넣어 보고 알아낸다. */
    @SuppressWarnings({"unchecked", "rawtypes"})
    static String names(Class<?> type) throws Exception {
        IntFunction<Object> byId;
        try {
            Field field = type.getDeclaredField("STREAM_CODEC");
            field.setAccessible(true);
            StreamCodec<ByteBuf, Object> codec = (StreamCodec)field.get(null);
            byId = id -> codec.decode(VarInt.write(Unpooled.buffer(), id));
        } catch (NoSuchFieldException e) {
            byId = (IntFunction)type.getDeclaredField("BY_ID").get(null);
        }
        TreeMap<Integer, String> ids = new TreeMap<>();
        for (int id = 0; ids.size() < type.getEnumConstants().length; id++) {
            String name = name((Enum<?>)byId.apply(id));
            if (!ids.containsValue(name)) ids.put(id, name);
        }
        String below = name((Enum<?>)byId.apply(-1)), above = name((Enum<?>)byId.apply(ids.lastKey() + 1)), far = name((Enum<?>)byId.apply(ids.lastKey() + 2));
        String otherwise = below.equals(above) && above.equals(far) ? below : above.equals(ids.lastEntry().getValue()) ? "~clamp" : "~wrap";
        return row(table(type), otherwise, ids);
    }

    /** 순서 번호로 오는 enum (readEnum). 표에 없는 번호면 바닐라는 접속을 끊는다. */
    static String ordinals(Class<?> type, String suffix) {
        TreeMap<Integer, String> ids = new TreeMap<>();
        for (Object e : type.getEnumConstants()) ids.put(ids.size(), name((Enum<?>)e));
        return row(table(type) + suffix, "!", ids);
    }

    /** net.minecraft.world.entity.animal.fox.Fox$Variant -> Fox.Variant */
    private static String table(Class<?> type) {
        return type.getName().substring(type.getPackageName().length() + 1).replace('$', '.');
    }

    private static String row(String table, String otherwise, TreeMap<Integer, String> ids) {
        return "@" + table + "\t" + otherwise + "\t" + ids.entrySet().stream().map(e -> e.getKey() + "=" + e.getValue()).collect(Collectors.joining(","));
    }
}
