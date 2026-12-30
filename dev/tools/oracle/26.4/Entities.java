import com.mojang.authlib.GameProfile;
import com.mojang.datafixers.util.Pair;
import com.mojang.serialization.Codec;
import com.mojang.serialization.DynamicOps;
import io.netty.buffer.ByteBuf;
import io.netty.buffer.ByteBufUtil;
import io.netty.buffer.Unpooled;
import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.io.PrintWriter;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.RecordComponent;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.KeyPairGenerator;
import java.security.PublicKey;
import java.time.Instant;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.EnumSet;
import java.util.HashMap;
import java.util.HashSet;
import java.util.HexFormat;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.OptionalInt;
import java.util.Random;
import java.util.Set;
import java.util.TreeMap;
import java.util.UUID;
import java.util.stream.Collectors;
import net.minecraft.SharedConstants;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.client.multiplayer.ClientRegistryLayer;
import net.minecraft.client.multiplayer.KnownPacksManager;
import net.minecraft.client.multiplayer.RegistryDataCollector;
import net.minecraft.client.player.RemotePlayer;
import net.minecraft.commands.arguments.EntityAnchorArgument;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.Holder;
import net.minecraft.core.Registry;
import net.minecraft.core.RegistryAccess;
import net.minecraft.core.Vec3i;
import net.minecraft.core.component.DataComponentPatch;
import net.minecraft.core.component.DataComponentType;
import net.minecraft.core.component.TypedDataComponent;
import net.minecraft.core.particles.BlockParticleOption;
import net.minecraft.core.particles.ColorParticleOption;
import net.minecraft.core.particles.DustColorTransitionOptions;
import net.minecraft.core.particles.DustParticleOptions;
import net.minecraft.core.particles.GeyserBaseParticleOptions;
import net.minecraft.core.particles.GeyserParticleOptions;
import net.minecraft.core.particles.ItemParticleOption;
import net.minecraft.core.particles.ParticleOptions;
import net.minecraft.core.particles.ParticleType;
import net.minecraft.core.particles.ParticleTypes;
import net.minecraft.core.particles.PowerParticleOption;
import net.minecraft.core.particles.SculkChargeParticleOptions;
import net.minecraft.core.particles.ShriekParticleOption;
import net.minecraft.core.particles.SimpleParticleType;
import net.minecraft.core.particles.SpellParticleOption;
import net.minecraft.core.particles.TrailParticleOption;
import net.minecraft.core.particles.VibrationParticleOption;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.core.registries.Registries;
import net.minecraft.nbt.CompoundTag;
import net.minecraft.nbt.NbtOps;
import net.minecraft.nbt.StringTag;
import net.minecraft.nbt.Tag;
import net.minecraft.nbt.TagParser;
import net.minecraft.network.LpVec3;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.VarInt;
import net.minecraft.network.VarLong;
import net.minecraft.network.chat.ChatType;
import net.minecraft.network.chat.ChatTypeDecoration;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.ComponentSerialization;
import net.minecraft.network.chat.FilterMask;
import net.minecraft.network.chat.LastSeenMessages;
import net.minecraft.network.chat.MessageSignature;
import net.minecraft.network.chat.RemoteChatSession;
import net.minecraft.network.chat.Style;
import net.minecraft.network.chat.numbers.NumberFormat;
import net.minecraft.network.chat.numbers.NumberFormatTypes;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.common.ClientboundUpdateTagsPacket;
import net.minecraft.network.protocol.configuration.ClientboundFinishConfigurationPacket;
import net.minecraft.network.protocol.configuration.ClientboundRegistryDataPacket;
import net.minecraft.network.protocol.configuration.ClientboundSelectKnownPacks;
import net.minecraft.network.protocol.configuration.ConfigurationProtocols;
import net.minecraft.network.protocol.game.ClientboundBossEventPacket;
import net.minecraft.network.protocol.game.ClientboundLevelParticlesPacket;
import net.minecraft.network.protocol.game.ClientboundMoveEntityPacket;
import net.minecraft.network.protocol.game.ClientboundPlayerLookAtPacket;
import net.minecraft.network.protocol.game.ClientboundSetObjectivePacket;
import net.minecraft.network.protocol.game.GameProtocols;
import net.minecraft.network.protocol.game.VecDelta;
import net.minecraft.network.protocol.game.VecDeltaCodec;
import net.minecraft.network.syncher.EntityDataAccessor;
import net.minecraft.network.syncher.EntityDataSerializer;
import net.minecraft.network.syncher.EntityDataSerializers;
import net.minecraft.network.syncher.SynchedEntityData;
import net.minecraft.resources.Identifier;
import net.minecraft.resources.ResourceKey;
import net.minecraft.server.Bootstrap;
import net.minecraft.sounds.SoundEvent;
import net.minecraft.sounds.SoundSource;
import net.minecraft.util.ExtraCodecs;
import net.minecraft.util.RandomSource;
import net.minecraft.util.random.WeightedList;
import net.minecraft.world.BossEvent;
import net.minecraft.world.Difficulty;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.damagesource.DamageSources;
import net.minecraft.world.entity.Entity;
import net.minecraft.world.entity.EntityAttachment;
import net.minecraft.world.entity.EntityReference;
import net.minecraft.world.entity.EntityType;
import net.minecraft.world.entity.EquipmentSlot;
import net.minecraft.world.entity.HumanoidArm;
import net.minecraft.world.entity.Pose;
import net.minecraft.world.entity.PositionPath;
import net.minecraft.world.entity.animal.armadillo.Armadillo;
import net.minecraft.world.entity.animal.golem.CopperGolemState;
import net.minecraft.world.entity.animal.sniffer.Sniffer;
import net.minecraft.world.entity.decoration.painting.PaintingVariant;
import net.minecraft.world.entity.npc.villager.Villager;
import net.minecraft.world.flag.FeatureFlags;
import net.minecraft.world.inventory.MenuType;
import net.minecraft.world.item.DyeColor;
import net.minecraft.world.item.Item;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.ItemStackTemplate;
import net.minecraft.world.item.SwingAnimationType;
import net.minecraft.world.item.component.ResolvableProfile;
import net.minecraft.world.level.GameType;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.WeatheringCopper;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.gameevent.BlockPositionSource;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.scores.DisplaySlot;
import net.minecraft.world.scores.Scoreboard;
import net.minecraft.world.scores.Team;
import net.minecraft.world.scores.TeamColor;
import net.minecraft.world.scores.criteria.ObjectiveCriteria;
import org.apache.logging.log4j.Level;
import org.apache.logging.log4j.core.config.Configurator;
import org.joml.Quaternionfc;
import org.joml.Vector3fc;
import sun.misc.Unsafe;

/**
 * 아이템, 메타데이터, 입자, 엔티티 패킷의 정답지.  사용: Entities build/capture.bin build/entities data/entities.tsv
 *   capture.txt   캡처에 든 관련 패킷마다 한 줄: 캡처 안의 차례, 이름, 바닐라가 푼 값
 *   samples.bin   바닐라 코덱이 적은 바이트와 그 값. 모든 구성요소·코덱·입자·패킷을 여러 값으로 만들고, 바이트를 망가뜨린 것도 넣는다
 *   entities.tsv  엔티티 종류, 메타데이터 칸과 처음 값, enum 이름표
 * 값은 show() 의 글로 적는다. C++ 쪽 짝은 src/app/verify_entities.cpp 의 Text 다.
 */
@SuppressWarnings({"unchecked", "rawtypes"})
public class Entities {
    static RegistryAccess.Frozen registries;
    static DynamicOps<Tag> ops;
    static StreamCodec<ByteBuf, Packet<?>> play;
    static final Map<String, Integer> packetIds = new HashMap<>();
    static Unsafe unsafe;

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        Field f = Unsafe.class.getDeclaredField("theUnsafe");
        f.setAccessible(true);
        unsafe = (Unsafe)f.get(null);
        f = net.minecraft.core.component.DataComponents.class.getDeclaredField("ENCODER_CACHE");
        f.setAccessible(true);
        reused = (com.google.common.cache.Cache<?, ?>)get(f.get(null), "cache");
        // 바닐라는 망가진 NBT 를 볼 때마다 PC 사양을 캐는 오류 보고서를 만든다. 빌려 쓰는 26.3 의 oshi 에는 26.4 가 찾는 SystemInfoFactory 가 없어 그 부분은 저절로 건너뛴다
        Configurator.setLevel("net.minecraft.SystemReport", Level.OFF);
        GameProtocols.CLIENTBOUND_TEMPLATE.details().listPackets((type, id) -> packetIds.put(type.id().getPath(), id));
        if (args.length == 1) {  // 표만. 캡처가 없으므로 레지스트리를 바닐라의 데이터로 만든다
            EntityLive.setup();
            List<net.minecraft.core.Registry<?>> all = new ArrayList<>();
            EntityLive.registries.registries().forEach(r -> all.add(r.value()));
            for (var r : net.minecraft.data.registries.VanillaRegistries.createWorldLookup().listRegistries().toList())
                if (all.stream().noneMatch(x -> x.key().equals(r.key()))) try { all.add(EntityLive.registry(r)); } catch (IllegalStateException shared) { }  // 값이 겹치는 월드 생성용 레지스트리는 필요 없다
            registries = new RegistryAccess.ImmutableRegistryAccess(all).freeze();
            var packs = net.minecraft.server.packs.repository.ServerPacksSource.createVanillaTrustedRepository();
            packs.reload();
            packs.setSelected(List.of("vanilla"));
            try (var resources = new net.minecraft.server.packs.resources.MultiPackResourceManager(net.minecraft.server.packs.PackType.SERVER_DATA, packs.openAllSelected())) {
                net.minecraft.tags.TagLoader.loadTagsForExistingRegistries(resources, registries).forEach(t -> t.apply());
            }
            BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);  // 아이템의 기본 구성요소도 이 레지스트리의 것으로
            ops = registries.createSerializationContext(NbtOps.INSTANCE);
            table(Path.of(args[0]));
            System.exit(0);
        }
        Path out = Files.createDirectories(Path.of(args[1]));
        capture(Path.of(args[0]), out.resolve("capture.txt"));
        table(Path.of(args[2]));
        stage("캡처와 표");
        samples(out.resolve("samples.bin"));
        System.exit(0);
    }

    // ---- 캡처 ----

    static void capture(Path in, Path out) throws Exception {
        KnownPacksManager known = new KnownPacksManager();
        RegistryDataCollector collector = new RegistryDataCollector();
        Map<String, Integer> counts = new TreeMap<>();
        try (DataInputStream data = new DataInputStream(new BufferedInputStream(Files.newInputStream(in), 1 << 20)); PrintWriter lines = new PrintWriter(Files.newBufferedWriter(out))) {
            for (int index = 0, state; (state = data.read()) >= 0; index++) {
                ByteBuf buf = Unpooled.buffer();
                VarInt.write(buf, data.readInt());
                buf.writeBytes(data.readNBytes(data.readInt()));
                if (state == 0) continue;
                Packet<?> packet = (Packet<?>)(state == 1 ? (StreamCodec)ConfigurationProtocols.CLIENTBOUND.codec() : play).decode(buf);
                if (buf.isReadable()) throw new IllegalStateException("남은 바이트: " + packet.type());
                if (packet instanceof ClientboundSelectKnownPacks p) known.trySelectingPacks(p.knownPacks());
                if (packet instanceof ClientboundRegistryDataPacket p) collector.appendContents(p.registry(), p.entries());
                if (state == 1 && packet instanceof ClientboundUpdateTagsPacket p) collector.appendTags(p.tags());
                if (packet instanceof ClientboundFinishConfigurationPacket) {
                    try (var resources = known.createResourceManager()) {
                        registries = collector.collectGameRegistries(resources, ClientRegistryLayer.createRegistryAccess().compositeAccess(), false);
                    }
                    ops = registries.createSerializationContext(NbtOps.INSTANCE);
                    play = (StreamCodec)GameProtocols.CLIENTBOUND_TEMPLATE.bind(RegistryFriendlyByteBuf.decorator(registries)).codec();
                    collector = new RegistryDataCollector();
                }
                String name = packet.type().id().getPath();
                if (PACKETS.containsKey(name)) {
                    lines.print(index + "\t" + name + "\t" + packet(packet) + "\n");
                    counts.merge(name, 1, Integer::sum);
                }
            }
        }
        System.out.println("캡처의 관련 패킷 " + counts.values().stream().mapToInt(i -> i).sum() + "개 " + counts);
    }

    // ---- 값을 글로 ----

    /** 이름으로 다루는 enum. 나머지는 순서 번호 */
    static final Set<Class<?>> NAMED = Set.of(Pose.class, DyeColor.class, HumanoidArm.class, Sniffer.State.class, Armadillo.ArmadilloState.class, CopperGolemState.class,
        WeatheringCopper.WeatherState.class, SwingAnimationType.class, EquipmentSlot.class);

    static String show(Object o) throws Exception {
        return switch (o) {
            case null -> "-";
            case Optional<?> v -> show(v.orElse(null));
            case OptionalInt v -> v.isPresent() ? show(v.getAsInt()) : "-";
            case Boolean v -> v.toString();
            case Float v -> v + "f";
            case Double v -> v + "d";
            case Number v -> v.toString();
            case String v -> StringTag.quoteAndEscape(v);
            case Identifier v -> show(v.toString());
            case ResourceKey<?> v -> show(v.identifier());
            case UUID v -> v.toString().replace("-", "");
            case Instant v -> show(v.toEpochMilli());
            case PublicKey v -> show(v.getEncoded());
            case byte[] v -> "x" + HexFormat.of().formatHex(v);
            case int[] v -> show(Arrays.stream(v).boxed().toList());
            case Tag v -> v.toString();
            case Component v -> encode(ComponentSerialization.CODEC, v);
            case NumberFormat v -> encode(NumberFormatTypes.CODEC, v);
            case GameProfile v -> encode(ExtraCodecs.STORED_GAME_PROFILE.codec(), v);
            case ResolvableProfile v -> encode(ResolvableProfile.CODEC, v);
            case ItemStack v -> stack(v);
            case ItemStackTemplate v -> stack(new ItemStack(v.item(), v.count(), v.components()));
            case Vec3 v -> tuple(v.x, v.y, v.z);
            case Vec3i v -> tuple(v.getX(), v.getY(), v.getZ());
            case Vector3fc v -> tuple(v.x(), v.y(), v.z());
            case Quaternionfc v -> tuple(v.x(), v.y(), v.z(), v.w());
            case ParticleOptions v -> particle(v);
            case Holder<?> v -> holder(v);
            case EntityType<?> v -> show(BuiltInRegistries.ENTITY_TYPE.getId(v));
            case MenuType<?> v -> show(BuiltInRegistries.MENU.getKey(v));
            case Block v -> show(BuiltInRegistries.BLOCK.getKey(v));
            case BlockState v -> show(Block.getId(v));
            case EntityReference<?> v -> show(v.getUUID());
            case EntityDataSerializer<?> v -> show(EntityDataSerializers.getSerializedId(v));
            case WeightedList<?> v -> show(v.unwrap());
            case MessageSignature v -> show(v.bytes());
            case LastSeenMessages.Packed v -> show(v.entries());
            case RemoteChatSession.Data v -> tuple(v.sessionId(), v.profilePublicKey().expiresAt(), v.profilePublicKey().key(), v.profilePublicKey().keySignature());
            case FilterMask v -> tuple(get(v, "type"), ((java.util.BitSet)get(v, "mask")).toByteArray());
            // C++ 의 VecDelta, PositionPath 는 두 모양을 한 구조체에 담는다: 걸음이 없으면 빈 목록과 false. Stepped 의 차례(끝, 걸음들, startImmediately)는 레코드 그대로다
            case VecDelta.Linear v -> tuple(v.xa(), v.ya(), v.za(), List.of(), false);
            case VecDelta.Stepped v -> tuple(0, 0, 0, v.steps(), v.startImmediately());
            case PositionPath.Linear v -> tuple(v.endPosition(), List.of(), false);
            case Pair<?, ?> v -> tuple(v.getFirst(), v.getSecond());
            case Enum<?> v -> NAMED.contains(v.getDeclaringClass()) ? show(Items.name(v)) : show(v.ordinal());
            case EnumSet<?> v -> show(v.stream().mapToInt(e -> 1 << e.ordinal()).sum());
            case Map<?, ?> v -> {
                TreeMap<String, String> sorted = new TreeMap<>();
                for (Map.Entry<?, ?> e : v.entrySet()) sorted.put(show(e.getKey()), show(e.getValue()));
                yield "{" + sorted.entrySet().stream().map(e -> e.getKey() + "=" + e.getValue()).collect(Collectors.joining(",")) + "}";
            }
            case Collection<?> v -> {
                List<String> all = new ArrayList<>();
                for (Object e : v) all.add(show(e));
                if (v instanceof Set) all.sort(null);
                yield "[" + String.join(",", all) + "]";
            }
            case Record v -> {
                List<Object> all = new ArrayList<>();
                for (RecordComponent c : v.getClass().getRecordComponents()) all.add(get(v, c.getName()));
                yield tuple(all.toArray());
            }
            default -> throw new IllegalStateException("글로 적는 법이 없음: " + o.getClass());
        };
    }

    static String tuple(Object... all) throws Exception {
        List<String> out = new ArrayList<>();
        for (Object o : all) out.add(show(o));
        return "(" + String.join(",", out) + ")";
    }

    /** 구성요소의 코덱은 equals 가 같으면 앞서 적은 글을 다시 준다. MobEffectInstance.equals 는 숨은 효과를 보지 않으므로 비우고 적는다 */
    static com.google.common.cache.Cache<?, ?> reused;

    static <T> String encode(Codec<T> codec, T value) {
        return codec.encodeStart(ops, value).getOrThrow().toString();
    }

    static String stack(ItemStack s) {
        if (s.isEmpty()) return "-";
        CompoundTag tag = new CompoundTag();
        tag.putString("id", BuiltInRegistries.ITEM.getKey(s.getItem()).toString());
        tag.putInt("count", s.getCount());
        tag.put("components", Items.compound(Items.tags(s.getComponents(), ops)));
        return tag.toString();
    }

    static String holder(Holder<?> h) throws Exception {
        if (h.kind() == Holder.Kind.REFERENCE) {
            ResourceKey<?> key = h.unwrapKey().orElseThrow();
            if (h.value() instanceof SoundEvent) return tuple(key, null);
            // C++ 가 번호로 다루는 것
            if (key.isFor(Registries.DIMENSION_TYPE) || key.isFor(Registries.WORLD_CLOCK)) return show(((Registry)registries.lookupOrThrow((ResourceKey)key.registryKey())).getId(h.value()));
            return show(key);
        }
        return switch (h.value()) {
            case SoundEvent v -> tuple(v.location(), v.fixedRange());
            case ChatType v -> encode(ChatType.DIRECT_CODEC, v);
            case PaintingVariant v -> encode(PaintingVariant.DIRECT_CODEC, v);
            default -> throw new IllegalStateException("내용째 온 " + h.value().getClass());
        };
    }

    /** C++ Particle 의 칸 순서 */
    static String particle(ParticleOptions o) throws Exception {
        int state = 0, color = -1, to = 0, water = 0, ticks = 0, entity = -1;
        float scale = 1, power = 1, roll = 0, yOffset = 0;
        Object item = null;
        Vec3 target = Vec3.ZERO;
        switch (o) {
            case SimpleParticleType p -> { }
            case BlockParticleOption p -> state = Block.getId(p.getState());
            case ColorParticleOption p -> color = (int)get(p, "color");
            case DustParticleOptions p -> { color = (int)get(p, "color"); scale = p.getScale(); }
            case DustColorTransitionOptions p -> { color = (int)get(p, "fromColor"); to = (int)get(p, "toColor"); scale = p.getScale(); }
            case SpellParticleOption p -> { color = (int)get(p, "color"); power = p.getPower(); }
            case PowerParticleOption p -> power = p.getPower();
            case net.minecraft.core.particles.BubbleColumnUpParticleOptions p -> power = p.popChance();
            case net.minecraft.core.particles.WaterCurrentDownParticleOptions p -> scale = p.radius();
            case GeyserParticleOptions p -> water = p.waterBlocks();
            case GeyserBaseParticleOptions p -> { water = p.waterBlocks(); power = p.burstImpulseBase(); }
            case SculkChargeParticleOptions p -> roll = p.roll();
            case ItemParticleOption p -> item = p.getItem();
            case TrailParticleOption p -> { target = p.target(); color = p.color(); ticks = p.duration(); }
            case ShriekParticleOption p -> ticks = p.getDelay();
            case VibrationParticleOption p -> {
                ticks = p.getArrivalInTicks();
                if (p.getDestination() instanceof BlockPositionSource b) target = b.getPosition(null).orElseThrow();
                else { entity = (int)get(p.getDestination(), "getId"); yOffset = (float)get(p.getDestination(), "yOffset"); }
            }
            default -> throw new IllegalStateException("모르는 입자 " + o.getClass());
        }
        return tuple(BuiltInRegistries.PARTICLE_TYPE.getKey(o.getType()), state, color, to, scale, power, roll, water, ticks, item, target, entity, yOffset);
    }

    /** 메서드나 칸 하나. 이름이 같으면 메서드가 먼저다. */
    static Object get(Object o, String name) throws Exception {
        for (Class<?> c = o.getClass(); c != null; c = c.getSuperclass()) {
            for (Method m : c.getDeclaredMethods())
                if (m.getName().equals(name) && m.getParameterCount() == 0) {
                    m.setAccessible(true);
                    return m.invoke(o);
                }
            for (Field f : c.getDeclaredFields())
                if (f.getName().equals(name)) {
                    f.setAccessible(true);
                    return f.get(o);
                }
        }
        throw new IllegalStateException(o.getClass() + " 에 " + name + " 이 없음");
    }

    static Object get(Object o, String name, Object otherwise) throws Exception {
        try {
            return get(o, name);
        } catch (IllegalStateException e) {
            return otherwise;
        }
    }

    /** 레코드가 아니거나 C++ 에서 칸을 묶은 패킷. 괄호가 묶음이다 */
    static final Map<String, String> FIELDS = new HashMap<>();
    static {
        String table = """
            add_entity getId getUUID getType (getX getY getZ) getMovement getXRot getYRot getYHeadRot getData
            move_entity_pos entityId getPositionDelta getYRot getXRot isOnGround hasRotation hasPosition
            move_entity_pos_rot entityId getPositionDelta getYRot getXRot isOnGround hasRotation hasPosition
            move_entity_rot entityId getPositionDelta getYRot getXRot isOnGround hasRotation hasPosition
            rotate_head entityId getYHeadRot
            projectile_power getId getAccelerationPower
            move_vehicle movingTo.position movingTo.yRot movingTo.xRot
            set_equipment getEntity getSlots
            set_passengers getVehicle getPassengers
            set_entity_link getSourceId getDestId
            update_attributes getEntityId getValues
            entity_event entityId getEventId
            animate getId getAction
            take_item_entity itemId playerId amount
            set_camera cameraId
            update_mob_effect getEntityId getEffect getEffectAmplifier getEffectDurationTicks isEffectAmbient isEffectVisible effectShowsIcon shouldBlend
            player_info_update actions entries
            player_abilities isInvulnerable isFlying canFly canInstabuild getFlyingSpeed getWalkingSpeed
            set_health getHealth getFood getSaturation
            set_experience getExperienceProgress getExperienceLevel getTotalExperience
            set_default_spawn_position respawnData.globalPos respawnData.yaw respawnData.pitch
            container_set_slot getContainerId getStateId getSlot getItem
            container_set_data getContainerId getId getValue
            container_close getContainerId
            open_screen getContainerId getType getTitle
            mount_screen_open getContainerId getInventoryColumns getEntityId
            sound getSound getSource (getX getY getZ) getVolume getPitch getSeed
            sound_entity getSound getSource getId getVolume getPitch getSeed
            stop_sound getName getSource
            level_particles particle overrideLimiter alwaysShow (x y z) (xDist yDist zDist) (xMaxSpeed yMaxSpeed zMaxSpeed) count randomizationType
            level_event getType getPos getData isGlobalEvent
            block_event getPos getB0 getB1 getBlock
            block_destruction getId getPos getProgress
            add_transient_block getPos getBlockState
            game_event event.id getParam
            initialize_border getNewCenterX getNewCenterZ getOldSize getNewSize getLerpTime getNewAbsoluteMaxSize getWarningBlocks getWarningTime
            set_border_center getNewCenterX getNewCenterZ
            set_border_lerp_size getOldSize getNewSize getLerpTime
            set_border_size getSize
            set_border_warning_delay getWarningDelay
            set_border_warning_distance getWarningBlocks
            set_titles_animation getFadeIn getStay getFadeOut
            clear_titles shouldResetTimes
            set_display_objective getSlot objectiveName
            set_player_team getName method getParameters getPlayers
            """;
        for (String line : table.split("\n")) FIELDS.put(line.substring(0, line.indexOf(' ')), line.substring(line.indexOf(' ') + 1));
    }

    static String packet(Packet<?> p) throws Exception {
        if (p instanceof ClientboundBossEventPacket) {
            Object op = get(p, "operation");
            return tuple(get(p, "id"), get(op, "getType"), get(op, "name", null), get(op, "progress", 0f), get(op, "color", 0), get(op, "overlay", 0), get(op, "darkenScreen", false),
                get(op, "playMusic", false), get(op, "createWorldFog", false));
        }
        if (p instanceof ClientboundPlayerLookAtPacket)
            return "(" + show(get(p, "fromAnchor")) + "," + tuple(get(p, "x"), get(p, "y"), get(p, "z")) + "," + ((boolean)get(p, "atEntity") ? tuple(get(p, "entity"), get(p, "toAnchor")) : "-") + ")";
        if (p instanceof ClientboundSetObjectivePacket o) {
            boolean full = o.getMethod() == ClientboundSetObjectivePacket.METHOD_ADD || o.getMethod() == ClientboundSetObjectivePacket.METHOD_CHANGE;
            return tuple(o.getObjectiveName(), o.getMethod(), full ? o.getDisplayName() : null, o.getRenderType(), o.getNumberFormat());
        }
        String fields = FIELDS.get(p.type().id().getPath());
        if (fields == null) return show(p);
        StringBuilder out = new StringBuilder("(");
        for (String t : fields.split(" ")) {
            if (out.length() > 1) out.append(',');
            if (t.startsWith("(")) out.append('(');
            Object v = p;
            for (String part : t.replaceAll("[()]", "").split("\\.")) v = get(v, part);
            out.append(show(v));
            if (t.endsWith(")")) out.append(')');
        }
        return out.append(')').toString();
    }

    // ---- 엔티티 종류표 ----

    static void table(Path path) throws Exception {
        List<String> out = new ArrayList<>();
        out.add("# 만든 파일: dev/tools/oracle.sh Entities build/capture.bin build/entities data/entities.tsv");
        out.add("# S 번호 코덱 / @이름표 (dev/tools/oracle/Items.java)");
        out.add("# T 번호 이름 너비 높이 눈높이 추적거리(청크) 갱신간격(틱) 태우는자리(x,y,z;...) 타는자리(x,y,z) 서있을때와크기가다른자세(이름=너비,높이,눈높이;...)");
        out.add("# F 번호 칸이름 코덱번호 처음값 읽기용   그 앞의 T 에 딸린 칸. 처음값은 통신 코덱의 바이트(16진수)이거나 레지스트리=이름");
        for (int i = 0; EntityDataSerializers.getSerializer(i) != null; i++) out.add("S\t" + i + "\t" + serializerName(EntityDataSerializers.getSerializer(i)));
        for (Class<?> c : List.of(Direction.class, Pose.class, HumanoidArm.class, Sniffer.State.class, Armadillo.ArmadilloState.class, CopperGolemState.class, WeatheringCopper.WeatherState.class,
            GameType.class, InteractionHand.class, Team.Visibility.class, Team.CollisionRule.class, TeamColor.class, DisplaySlot.class, ClientboundLevelParticlesPacket.RandomizationType.class,
            ChatTypeDecoration.Parameter.class, Class.forName("net.minecraft.network.chat.FilterMask$Type"))) out.add(Items.names(c));
        for (Class<?> c : List.of(SoundSource.class, BossEvent.BossBarColor.class, BossEvent.BossBarOverlay.class, ObjectiveCriteria.RenderType.class, EntityAnchorArgument.Anchor.class,
            Class.forName("net.minecraft.network.protocol.game.ClientboundBossEventPacket$OperationType"))) out.add(Items.ordinals(c, ""));
        out.add(Items.ordinals(EquipmentSlot.class, ".ordinal"));

        // 화면도 서버도 없이 엔티티를 만들 수 있을 만큼만 채운 월드
        ClientLevel level = (ClientLevel)unsafe.allocateInstance(ClientLevel.class);
        ClientPacketListener connection = (ClientPacketListener)unsafe.allocateInstance(ClientPacketListener.class);
        set(connection, "enabledFeatures", FeatureFlags.VANILLA_SET);
        set(connection, "scoreboard", new Scoreboard());
        ClientLevel.ClientLevelData data = new ClientLevel.ClientLevelData(Difficulty.NORMAL, false, false);
        Map<String, Object> parts = Map.of("registryAccess", registries, "isClientSide", true, "random", RandomSource.create(1), "levelData", data, "clientLevelData", data, "connection", connection,
            "damageSources", new DamageSources(registries), "environmentAttributes", EnvironmentAttributeSystem.builder().build());
        for (var e : parts.entrySet()) set(level, e.getKey(), e.getValue());

        int fields = 0, failed = 0;
        for (EntityType<?> type : BuiltInRegistries.ENTITY_TYPE) {
            var d = type.getDimensions();
            String head = "T\t" + BuiltInRegistries.ENTITY_TYPE.getId(type) + "\t" + EntityType.getKey(type) + "\t" + d.width() + "\t" + d.height() + "\t" + d.eyeHeight() + "\t"
                + type.clientTrackingRange() + "\t" + type.updateInterval();
            var points = (Map<EntityAttachment, List<Vec3>>)get(d.attachments(), "attachments");
            head += "\t" + points.get(EntityAttachment.PASSENGER).stream().map(Entities::point).collect(Collectors.joining(";")) + "\t" + point(points.get(EntityAttachment.VEHICLE).getFirst());
            Entity entity, again;
            try {
                entity = create(type, level);
                again = create(type, level);
            } catch (Exception e) {
                failed++;
                System.out.println("만들지 못한 엔티티: " + type + " " + e + " " + Arrays.stream(e.getStackTrace()).limit(4).toList());
                out.add(head + "\t");
                continue;
            }
            List<String> poses = new ArrayList<>();
            for (Pose pose : Pose.values())
                if (!size(entity, pose).equals(size(entity, Pose.STANDING))) poses.add(pose.getSerializedName() + "=" + size(entity, pose));
            out.add(head + "\t" + String.join(";", poses));
            Map<Integer, String> names = new HashMap<>();
            for (Class<?> c = entity.getClass(); c != Object.class; c = c.getSuperclass())
                for (Field a : c.getDeclaredFields())
                    if (Modifier.isStatic(a.getModifiers()) && a.getType() == EntityDataAccessor.class) {
                        a.setAccessible(true);
                        names.put(((EntityDataAccessor<?>)a.get(null)).id(), c.getSimpleName() + "." + a.getName());
                    }
            SynchedEntityData.DataItem<?>[] items = (SynchedEntityData.DataItem<?>[])get(entity.getEntityData(), "itemsById"), others = (SynchedEntityData.DataItem<?>[])get(again.getEntityData(), "itemsById");
            for (int i = 0; i < items.length; i++) {
                EntityDataSerializer codec = items[i].getAccessor().serializer();
                Object value = items[i].getValue();
                if (names.get(i) == null) throw new IllegalStateException("이름 없는 칸: " + type + " " + i);
                if (!show(value).equals(show(others[i].getValue()))) {
                    System.out.println("만들 때마다 다른 처음 값: " + type + " " + names.get(i));
                    if (names.get(i).equals("ZombieVillager.DATA_VILLAGER_DATA")) value = Villager.createDefaultVillagerData();
                }
                String text;
                if (codec == EntityDataSerializers.PAINTING_VARIANT) text = "minecraft:painting_variant=";  // 늘 첫 항목 (VariantUtils.getAny)
                else if (value instanceof Holder<?> h) text = h.unwrapKey().orElseThrow().registry() + "=" + h.unwrapKey().orElseThrow().identifier();
                else text = HexFormat.of().formatHex(bytes(codec.codec(), value));
                out.add("F\t" + i + "\t" + names.get(i) + "\t" + EntityDataSerializers.getSerializedId(codec) + "\t" + text + "\t" + show(value));
                fields++;
            }
        }
        Files.writeString(path, String.join("\n", out) + "\n");
        System.out.println("엔티티 " + BuiltInRegistries.ENTITY_TYPE.size() + "종류 (실패 " + failed + "), 메타데이터 칸 " + fields + "개, " + Files.size(path) / 1024 + "KB");
    }

    static String point(Vec3 v) {
        return v.x + "," + v.y + "," + v.z;
    }

    static String size(Entity e, Pose pose) {
        var d = e.getDimensions(pose);
        return d.width() + "," + d.height() + "," + d.eyeHeight();
    }

    static Entity create(EntityType type, ClientLevel level) throws Exception {
        Entity e = (Entity)((EntityType.EntityFactory)get(type, "factory")).create(type, level);
        return e != null ? e : new RemotePlayer(level, new GameProfile(new UUID(0, 0), "a"));
    }

    static void set(Object o, String name, Object value) throws Exception {
        for (Class<?> c = o.getClass(); c != null; c = c.getSuperclass())
            for (Field f : c.getDeclaredFields())
                if (f.getName().equals(name)) {
                    f.setAccessible(true);
                    f.set(o, value);
                    return;
                }
        throw new IllegalStateException(o.getClass() + " 에 " + name + " 이 없음");
    }

    static String serializerName(EntityDataSerializer<?> s) throws Exception {
        for (Field f : EntityDataSerializers.class.getDeclaredFields())
            if (EntityDataSerializer.class.isAssignableFrom(f.getType()) && f.get(null) == s) return f.getName();
        throw new IllegalStateException("이름 없는 코덱");
    }

    // ---- 표본 ----

    interface Text { String of(Object value) throws Exception; }

    /** 표본의 종류. exact 면 바닐라가 다시 적지 않은 원래 바이트도 비교한다. 글(Component)이 든 것은 바닐라가 모양을 고쳐 적으므로 아니다. */
    record Kind(char tag, String name, boolean exact, byte[] head, StreamCodec codec, Text text) {
        Object decode(byte[] raw) {
            ByteBuf b = Unpooled.buffer().writeBytes(head).writeBytes(raw);
            Object v = codec.decode(head.length > 0 ? b : new RegistryFriendlyByteBuf(b, registries));
            if (b.isReadable()) throw new IllegalStateException("남은 바이트 " + b.readableBytes());
            return v;
        }

        byte[] encode(Object v) {
            ByteBuf b = Unpooled.buffer();
            codec.encode(head.length > 0 ? b : new RegistryFriendlyByteBuf(b, registries), v);
            b.skipBytes(head.length);
            return ByteBufUtil.getBytes(b);
        }
    }

    static byte[] bytes(StreamCodec codec, Object value) {
        RegistryFriendlyByteBuf b = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
        codec.encode(b, value);
        return ByteBufUtil.getBytes(b);
    }

    static final Random random = new Random(263);
    static DataOutputStream samples;
    static final Map<String, Integer> written = new TreeMap<>();
    static final Set<String> seen = new HashSet<>(), covered = new HashSet<>();
    static int rejected, unwritable;
    static final List<ItemStack> stacks = new ArrayList<>();

    static void write(Kind k, int refused, byte[] raw, String text) throws IOException {
        if (!seen.add(k.tag + k.name + Arrays.hashCode(raw) + " " + raw.length)) return;
        samples.writeByte(k.tag);
        samples.writeByte(refused);
        for (byte[] part : new byte[][] {k.name.getBytes(StandardCharsets.UTF_8), raw, text.getBytes(StandardCharsets.UTF_8)}) {
            samples.writeInt(part.length);
            samples.write(part);
        }
        if (refused == 0) {
            written.merge("" + k.tag, 1, Integer::sum);
            covered.add(k.tag + k.name);
        }
    }

    static boolean sample(Kind k, byte[] raw) throws IOException {
        Object v;
        try {
            v = k.decode(raw);
        } catch (Throwable e) {  // 망가진 길이로 큰 배열을 잡으려다 나는 OutOfMemoryError 까지
            rejected++;
            write(k, 1, raw, "");
            return false;
        }
        try {
            byte[] again = k.encode(v);
            reused.invalidateAll();
            String text = k.text.of(k.decode(again)), first = k.text.of(v);
            // 글자가 깨진 문자열은 자바가 U+FFFD 로 바꾸므로 비교하지 않는다
            if (first.indexOf('\uFFFD') >= 0 || !StandardCharsets.UTF_8.newEncoder().canEncode(first)) throw new IllegalStateException("깨진 글자");
            write(k, 0, again, text);
            if (k.exact) write(k, 0, raw, first);
            return true;
        } catch (Throwable e) {
            unwritable++;  // 통신으로는 오지만 영구 코덱이 받지 않는 값 (음수 영양 등). 비교할 정답이 없다
            return false;
        }
    }

    static void mutate(Kind k, byte[] good, int times) throws IOException {
        for (int i = 0; i < times && good.length > 0; i++) {
            byte[] b = good.clone();
            for (int n = 1 + random.nextInt(2); n > 0; n--) b[random.nextInt(b.length)] = (byte)(random.nextBoolean() ? random.nextInt(24) - 4 : random.nextInt(256));
            sample(k, b);
        }
    }

    static byte[] generate(String spec) throws Exception {
        RegistryFriendlyByteBuf b = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
        gen(spec, b);
        return ByteBufUtil.getBytes(b);
    }

    /** 글대로 만든 바이트 여러 개와 그것을 망가뜨린 것. 하나도 못 풀면 글이 틀린 것이다 */
    static void generated(Kind k, String spec, int times, int mutations) throws Exception {
        // 엔티티와 패킷의 글은 크기 제한 없이 읽는다. 망가뜨리면 바닐라가 몇 GB 짜리 배열을 잡으려다 한참 멈추므로 그대로만 쓴다
        if (k.tag != 'C' && spec.replaceAll("[rh]\\(\\w+", "").matches(".*[CZNQ].*")) mutations = 0;
        int good = 0;
        for (int i = 0; i < times; i++) {
            byte[] raw = generate(spec);
            if (sample(k, raw)) good++;
            mutate(k, raw, mutations);
        }
        if (good * 2 < times) System.out.println("확인 필요: " + k.tag + " " + k.name + " 표본 " + times + "개 가운데 " + good + "개만 풀림");
    }

    static void samples(Path out) throws Exception {
        samples = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(out)));
        for (String s : TEXTS) texts.add(ComponentSerialization.CODEC.parse(ops, snbt(s)).getOrThrow());
        for (String s : STYLES) styles.add(Style.Serializer.CODEC.parse(ops, snbt(s)).getOrThrow());
        stacks.add(new ItemStack(BuiltInRegistries.ITEM.getValue(Identifier.parse("stone")), 3));

        // 구성요소: 영구 코덱 모양으로 적은 값, 통신 모양으로 만든 값(~), 모든 아이템의 기본값
        Map<DataComponentType<?>, Kind> kinds = new HashMap<>();
        for (DataComponentType type : BuiltInRegistries.DATA_COMPONENT_TYPE) {
            String name = Items.name(type), path = name.substring(10);
            kinds.put(type, new Kind('C', name, !REWRITTEN.contains(path), new byte[0], type.streamCodec(), v -> Items.persistent(type, v, ops).toString()));
        }
        for (String line : COMPONENTS.split("\n")) {
            int space = line.indexOf(' ');
            DataComponentType type = BuiltInRegistries.DATA_COMPONENT_TYPE.getValue(Identifier.parse(line.substring(0, space)));
            if (type == null) throw new IllegalStateException("없는 구성요소: " + line);
            Kind k = kinds.get(type);
            for (String value : line.substring(space).split(" \\| ")) {
                value = value.strip();
                if (value.startsWith("~")) {
                    generated(k, value.substring(1), 8, 2);
                    stacks.add(withComponent(type, k.decode(generate(value.substring(1).replaceAll("<(\\d+)>", "#0")))));
                } else {
                    Codec<Object> codec = type.codecOrThrow();
                    Object v = codec.parse(ops, snbt(value)).getOrThrow(m -> new IllegalStateException(line + ": " + m));
                    byte[] raw = k.encode(v);
                    if (!sample(k, raw)) throw new IllegalStateException("표본이 풀리지 않음: " + line);
                    mutate(k, raw, k.exact ? 8 : 2);  // 망가진 글은 바닐라가 오류 글을 만드는 데 오래 걸린다
                    stacks.add(withComponent(type, v));
                }
            }
        }
        System.out.println("표본을 만들지 못한 구성요소: " + kinds.values().stream().map(Kind::name).filter(n -> !covered.contains("C" + n)).toList());

        stage("구성요소");
        Kind stack = new Kind('I', "item_stack", false, new byte[0], ItemStack.OPTIONAL_STREAM_CODEC, Entities::show);
        Kind template = new Kind('I', "item_template", false, new byte[0], ItemStackTemplate.STREAM_CODEC, Entities::show);
        sample(stack, new byte[] {0});
        for (Item item : BuiltInRegistries.ITEM) {
            sample(stack, bytes(ItemStack.OPTIONAL_STREAM_CODEC, new ItemStack(item, 1 + random.nextInt(99))));
            for (TypedDataComponent<?> c : item.components()) sample(kinds.get(c.type()), kinds.get(c.type()).encode(c.value()));
        }
        for (ItemStack s : List.copyOf(stacks)) {
            byte[] raw = bytes(ItemStack.OPTIONAL_STREAM_CODEC, s);
            sample(stack, raw);
            mutate(stack, raw, 2);
            sample(template, bytes(ItemStackTemplate.STREAM_CODEC, ItemStackTemplate.fromNonEmptyStack(s)));
        }

        stage("아이템");
        // 입자, 메타데이터 코덱
        for (ParticleType<?> type : BuiltInRegistries.PARTICLE_TYPE) {
            String name = BuiltInRegistries.PARTICLE_TYPE.getKey(type).getPath(), spec = PARTICLES.getOrDefault(name, "");
            if (spec.isEmpty() != type instanceof SimpleParticleType) throw new IllegalStateException("옵션을 모르는 입자: " + name);
            generated(new Kind('P', "minecraft:" + name, !name.equals("item"), new byte[0], ParticleTypes.STREAM_CODEC, Entities::show), "#" + BuiltInRegistries.PARTICLE_TYPE.getId(type) + spec,
                spec.isEmpty() ? 1 : 8, spec.isEmpty() ? 0 : 3);
        }
        for (int i = 0; EntityDataSerializers.getSerializer(i) != null; i++) {
            EntityDataSerializer<?> s = EntityDataSerializers.getSerializer(i);
            String name = serializerName(s), spec = SERIALIZERS.get(name);
            if (spec == null) throw new IllegalStateException("모양을 모르는 코덱: " + name);
            generated(new Kind('S', name, exact(spec), new byte[0], s.codec(), Entities::show), spec, 12, 3);
        }

        stage("입자와 메타데이터 코덱");
        // 패킷
        for (var e : PACKETS.entrySet()) {
            Integer id = packetIds.get(e.getKey());
            if (id == null) throw new IllegalStateException("없는 패킷: " + e.getKey());
            ByteBuf head = VarInt.write(Unpooled.buffer(), id);
            generated(new Kind('K', e.getKey(), exact(e.getValue()), ByteBufUtil.getBytes(head), play, v -> packet((Packet<?>)v)), e.getValue(), 12, 5);
        }
        stage("패킷");
        // 움직임 묶음을 기준 자리에서 풀기
        for (int i = 0; i < 400; i++) {
            Vec3 base = new Vec3(coordinate(), coordinate(), coordinate());
            byte[] raw = generate(PACKETS.get("move_entity_pos"));
            VecDeltaCodec positions = new VecDeltaCodec();
            positions.setBase(base);
            var move = ClientboundMoveEntityPacket.Pos.STREAM_CODEC.decode(new RegistryFriendlyByteBuf(Unpooled.wrappedBuffer(raw), registries));
            byte[] both = ByteBufUtil.getBytes(Unpooled.buffer().writeDouble(base.x).writeDouble(base.y).writeDouble(base.z).writeBytes(raw));
            write(new Kind('V', "delta", true, new byte[0], null, null), 0, both, show(move.getPositionDelta().decode(positions)));
        }
        samples.close();
        System.out.println("표본 " + written + " (C 구성요소, I 아이템, P 입자, S 메타데이터 코덱, K 패킷, V 움직임) · 바닐라가 거절한 바이트 " + rejected + "개 · 영구 코덱이 적지 못해 뺀 것 " + unwritable
            + "개 · " + Files.size(out) / 1024 + "KB");
    }

    static long began = System.nanoTime();

    static void stage(String name) {
        System.out.println(name + " " + (System.nanoTime() - began) / 1000000 + "ms, 메모리 " + (Runtime.getRuntime().totalMemory() - Runtime.getRuntime().freeMemory()) / 1048576 + "MB");
        began = System.nanoTime();
    }

    static double coordinate() {
        return switch (random.nextInt(4)) {
            case 0 -> 0;
            case 1 -> random.nextInt(-200000, 200000) / 4096.0 + random.nextInt(-1, 2) / 8192.0;  // 반올림의 경계
            case 2 -> random.nextDouble(-3e7, 3e7);
            default -> random.nextDouble(-1, 1);
        };
    }

    static ItemStack withComponent(DataComponentType type, Object value) {
        List<Item> all = BuiltInRegistries.ITEM.stream().toList();
        Item item = all.get(1 + random.nextInt(all.size() - 1));
        List<DataComponentType<?>> defaults = List.copyOf(item.components().keySet());
        DataComponentPatch.Builder patch = DataComponentPatch.builder().set(type, value);
        DataComponentType<?> gone = defaults.get(random.nextInt(defaults.size()));
        if (gone != type && random.nextBoolean()) patch.remove(gone);
        return new ItemStack(BuiltInRegistries.ITEM.wrapAsHolder(item), 1 + random.nextInt(64), patch.build());
    }

    static Tag snbt(String text) throws Exception {
        return TagParser.create(NbtOps.INSTANCE).parseFully(text);
    }

    // ---- 통신 모양을 적은 글 ----

    static boolean exact(String spec) {
        return !spec.replaceAll("[rh]\\(\\w+", "").replaceAll("'[^']*'", "").matches(".*[CZTtYNQ].*");
    }

    /**
     * 글대로 무작위 바이트를 적는다. 글이 맞는지는 바닐라가 풀어서 확인한다.
     *   b B s i l f d v V  기본형(v V 는 VarInt, VarLong)   <n> n 보다 작은 VarInt   #n 그 VarInt   $hh 그 바이트   '글' 그 문자열
     *   S 문자열  n 사람 이름  I 이름표  U uuid  P 블록 자리  L LpVec3  R 상대 비트  w 블록 상태  A 바이트 배열  M 서명  K 공개 열쇠
     *   C 글  Z 스타일  N 숫자 모양  Q 채팅 종류  T 아이템(빈 칸도)  t 아이템 틀  Y 입자
     *   r(레지스트리) 번호   h(레지스트리;모양) 번호이거나 내용째   ?x 있거나 없음   *x 여럿   +x 하나 이상   (..) 묶음   {a;b} 하나 고름
     */
    static void gen(String s, RegistryFriendlyByteBuf o) throws Exception {
        for (int at = 0, end; at < s.length(); at = end) {
            end = end(s, at);
            one(s.substring(at, end), o);
        }
    }

    static int end(String s, int at) {
        char c = s.charAt(at);
        if (c == '?' || c == '*' || c == '+') return end(s, at + 1);
        if (c == 'r' || c == 'h') at++;
        if ("({<".indexOf(s.charAt(at)) >= 0) {
            for (int depth = 0;; at++) {
                if ("({<".indexOf(s.charAt(at)) >= 0) depth++;
                if (")}>".indexOf(s.charAt(at)) >= 0 && --depth == 0) return at + 1;
            }
        }
        if (c == '\'') return s.indexOf('\'', at + 1) + 1;
        if (c == '$') return at + 3;
        if (c == '#') while (at + 1 < s.length() && Character.isDigit(s.charAt(at + 1))) at++;
        return at + 1;
    }

    static List<String> alternatives(String s) {
        List<String> out = new ArrayList<>();
        int from = 0;
        for (int at = 0; at < s.length();) {
            if (s.charAt(at) == ';') {
                out.add(s.substring(from, at));
                from = ++at;
            } else at = end(s, at);
        }
        out.add(s.substring(from));
        return out;
    }

    static int below(int n) {
        return random.nextInt(25) == 0 ? (random.nextBoolean() ? n + random.nextInt(3) : -1 - random.nextInt(3)) : random.nextInt(n);
    }

    static final List<Component> texts = new ArrayList<>();
    static final List<Style> styles = new ArrayList<>();
    static byte[] publicKey;

    static void one(String e, RegistryFriendlyByteBuf o) throws Exception {
        String rest = e.substring(1);
        switch (e.charAt(0)) {
            case ' ' -> { }
            case 'b' -> o.writeBoolean(random.nextBoolean());
            case 'B' -> o.writeByte(random.nextInt());
            case 's' -> o.writeShort(random.nextInt(3) == 0 ? 0 : random.nextInt());
            case 'i' -> o.writeInt(integer());
            case 'l' -> o.writeLong(random.nextBoolean() ? integer() : random.nextLong());
            case 'f' -> o.writeFloat(real());
            case 'd' -> o.writeDouble(random.nextBoolean() ? real() : random.nextInt(8) == 0 ? Double.longBitsToDouble(random.nextLong()) : random.nextDouble(-3e7, 3e7));
            case 'v' -> VarInt.write(o, integer());
            case 'V' -> VarLong.write(o, random.nextBoolean() ? integer() : random.nextLong());
            case '<' -> VarInt.write(o, below(Integer.parseInt(rest.substring(0, rest.length() - 1))));
            case '#' -> VarInt.write(o, Integer.parseInt(rest));
            case '$' -> o.writeByte(Integer.parseInt(rest, 16));
            case '\'' -> o.writeUtf(rest.substring(0, rest.length() - 1));
            case 'S' -> o.writeUtf(pick("", "abc", "한글 이름", "a\"b'c\\", "표정 😀", "§c색 1.5f", "줄\n바꿈\t\u0001", Integer.toString(random.nextInt(), 36)));
            case 'n' -> o.writeUtf(pick("", "Notch", "a_b", "0123456789abcdef", Integer.toString(random.nextInt(1 << 30), 36)));
            case 'I' -> o.writeUtf(pick("minecraft:stone", "my:path/to.x-1", "a:b", "minecraft:" + Integer.toString(random.nextInt(1 << 30), 36)));
            case 'U' -> o.writeUUID(new UUID(random.nextLong(), random.nextLong()));
            case 'P' -> o.writeBlockPos(new BlockPos(random.nextInt(-30000000, 30000000), random.nextInt(-2048, 2048), random.nextInt(-30000000, 30000000)));
            case 'L' -> LpVec3.write(o, random.nextInt(6) == 0 ? Vec3.ZERO : new Vec3(random.nextGaussian(), random.nextGaussian(), random.nextGaussian()).scale(Math.pow(10, random.nextInt(-5, 9))));
            case 'R' -> o.writeInt(random.nextInt(10) == 0 ? random.nextInt() : random.nextInt(512));
            case 'w' -> VarInt.write(o, random.nextInt(Block.BLOCK_STATE_REGISTRY.size()));
            case 'A' -> {
                byte[] a = new byte[random.nextInt(6)];
                for (int i = 0; i < a.length; i++) a[i] = (byte)(random.nextInt(3) == 0 ? 0 : random.nextInt());
                o.writeByteArray(a);
            }
            case 'M' -> {
                byte[] a = new byte[256];
                random.nextBytes(a);
                o.writeBytes(a);
            }
            case 'K' -> {
                if (publicKey == null) { var rsa = KeyPairGenerator.getInstance("RSA"); rsa.initialize(1024); publicKey = rsa.generateKeyPair().getPublic().getEncoded(); }  // 26.3 의 Crypt.generateKeyPair 가 하던 것
                o.writeByteArray(publicKey);
            }
            case 'C' -> ComponentSerialization.TRUSTED_STREAM_CODEC.encode(o, texts.get(random.nextInt(texts.size())));
            case 'Z' -> Style.Serializer.TRUSTED_STREAM_CODEC.encode(o, styles.get(random.nextInt(styles.size())));
            case 'N' -> gen("{#0;#1Z;#2C}", o);
            case 'Q' -> gen("h(chat_type;(S*<3>Z)(S*<3>Z))C?C", o);
            case 'T' -> ItemStack.OPTIONAL_STREAM_CODEC.encode(o, random.nextInt(4) == 0 ? ItemStack.EMPTY : stacks.get(random.nextInt(stacks.size())));
            case 't' -> ItemStackTemplate.STREAM_CODEC.encode(o, ItemStackTemplate.fromNonEmptyStack(stacks.get(random.nextInt(stacks.size()))));
            case 'Y' -> {
                int id = random.nextInt(BuiltInRegistries.PARTICLE_TYPE.size());
                List<String> names = List.copyOf(PARTICLES.keySet());
                String name = random.nextBoolean() ? names.get(random.nextInt(names.size())) : BuiltInRegistries.PARTICLE_TYPE.getKey(BuiltInRegistries.PARTICLE_TYPE.byId(id)).getPath();
                VarInt.write(o, BuiltInRegistries.PARTICLE_TYPE.getId(BuiltInRegistries.PARTICLE_TYPE.getValue(Identifier.parse(name))));
                gen(PARTICLES.getOrDefault(name, ""), o);
            }
            case 'r' -> VarInt.write(o, random.nextInt(size(rest.substring(1, rest.length() - 1))));
            case 'h' -> {
                int split = rest.indexOf(';');
                if (random.nextInt(3) > 0) VarInt.write(o, 1 + random.nextInt(size(rest.substring(1, split))));
                else {
                    VarInt.write(o, 0);
                    gen(rest.substring(split + 1, rest.length() - 1), o);
                }
            }
            case '?' -> {
                boolean there = random.nextBoolean();
                o.writeBoolean(there);
                if (there) gen(rest, o);
            }
            case '*', '+' -> {
                int n = random.nextInt(3) + (e.charAt(0) == '+' ? 1 : 0);
                VarInt.write(o, n);
                for (int i = 0; i < n; i++) gen(rest, o);
            }
            case '(' -> gen(rest.substring(0, rest.length() - 1), o);
            case '{' -> {
                List<String> all = alternatives(rest.substring(0, rest.length() - 1));
                gen(all.get(random.nextInt(all.size())), o);
            }
            default -> throw new IllegalStateException("모르는 글자: " + e);
        }
    }

    static int size(String registry) {
        return ((Registry<?>)registries.lookupOrThrow((ResourceKey)ResourceKey.createRegistryKey(Identifier.parse(registry)))).size();
    }

    static String pick(String... all) {
        return all[random.nextInt(all.length)];
    }

    static int integer() {
        int kind = random.nextInt(10);
        return kind < 7 ? random.nextInt(130) : kind < 9 ? random.nextInt(1 << 20) : random.nextInt();
    }

    static float real() {
        return switch (random.nextInt(8)) {
            case 0 -> 0;
            case 1 -> -0.0F;
            case 2 -> 1;
            case 3 -> Float.intBitsToFloat(random.nextInt());
            case 4 -> random.nextInt(-100, 100) * 1e6F;
            default -> random.nextFloat() * 20 - 10;
        };
    }

    static final Map<String, String> PARTICLES = new TreeMap<>();
    static {
        for (String n : List.of("block", "block_marker", "falling_dust", "dust_pillar", "block_crumble")) PARTICLES.put(n, "w");
        for (String n : List.of("entity_effect", "tinted_leaves", "flash", "geyser", "geyser_plume")) PARTICLES.put(n, "i");
        for (String n : List.of("effect", "instant_effect", "dust", "geyser_base", "geyser_poof")) PARTICLES.put(n, "if");
        PARTICLES.putAll(Map.of("dust_color_transition", "iif", "dragon_breath", "f", "sculk_charge", "f", "item", "t", "trail", "dddiv", "shriek", "v", "vibration", "{#0P;#1vf}v"));
        PARTICLES.putAll(Map.of("current_down", "f", "bubble_column_up", "f"));
    }

    static final Map<String, String> SERIALIZERS = new HashMap<>();
    static {
        String table = """
            BYTE B
            INT v
            LONG V
            FLOAT f
            STRING S
            COMPONENT C
            OPTIONAL_COMPONENT ?C
            ITEM_STACK T
            BOOLEAN b
            ROTATIONS fff
            BLOCK_POS P
            OPTIONAL_BLOCK_POS ?P
            DIRECTION <6>
            OPTIONAL_LIVING_ENTITY_REFERENCE ?U
            BLOCK_STATE w
            OPTIONAL_BLOCK_STATE {#0;w}
            PARTICLE Y
            PARTICLES *Y
            VILLAGER_DATA r(villager_type)r(villager_profession)v
            OPTIONAL_UNSIGNED_INT v
            POSE <18>
            CAT_VARIANT r(cat_variant)
            CAT_SOUND_VARIANT r(cat_sound_variant)
            COW_VARIANT r(cow_variant)
            COW_SOUND_VARIANT r(cow_sound_variant)
            WOLF_VARIANT r(wolf_variant)
            WOLF_SOUND_VARIANT r(wolf_sound_variant)
            FROG_VARIANT r(frog_variant)
            PIG_VARIANT r(pig_variant)
            PIG_SOUND_VARIANT r(pig_sound_variant)
            CHICKEN_VARIANT r(chicken_variant)
            CHICKEN_SOUND_VARIANT r(chicken_sound_variant)
            ZOMBIE_NAUTILUS_VARIANT r(zombie_nautilus_variant)
            OPTIONAL_GLOBAL_POS ?(IP)
            PAINTING_VARIANT h(painting_variant;#3#2I?C?C)
            SNIFFER_STATE <7>
            ARMADILLO_STATE <4>
            COPPER_GOLEM_STATE <5>
            WEATHERING_COPPER_STATE <4>
            VECTOR3 fff
            QUATERNION ffff
            RESOLVABLE_PROFILE {$01Un;$00?n?U}{#0;#1'textures'S?S;#2'textures'S?S'b'S?S}?I?I?I?b
            HUMANOID_ARM <2>
            DYE_COLOR <16>
            """;
        for (String line : table.split("\n")) SERIALIZERS.put(line.substring(0, line.indexOf(' ')), line.substring(line.indexOf(' ') + 1));
    }

    /** 다루는 패킷과 그 모양 */
    static final Map<String, String> PACKETS = new TreeMap<>();
    static {
        String spawn = "(r(dimension_type)I<4>{#0;#1;#4}b?(IP)vv)", properties = "{#0;#1'textures'S?S;#2'textures'S?S'b'S?S}", team = "(CCC<4><4>?<16>B)", sound = "h(sound_event;I?f)";
        String table = """
            add_entity vUr(entity_type)dddLBBBv
            remove_entities *v
            set_entity_data v{;$00#0B;$08#3f$09#9fff$0d#13?U;$11#7T$06#6?C}$ff
            move_entity_pos v{#0sss;#1sss;#2bvsss;#5bvsssvsss}
            move_entity_pos_rot v{#0sss;#1sss;#2bvsss;#5bvsssvsss}BB
            move_entity_rot vbBB
            entity_position_sync v{#0ddd;#1+(dddv)b}fffb
            teleport_entity vddddddffRb
            rotate_head vB
            set_entity_motion vL
            add_entity_motion vL
            move_minecart_along_track v*(ddddddBBf)
            projectile_power vd
            move_vehicle dddff
            set_equipment v{$00T;$82T$05T;$81T$86T$07T;$84T$03T}
            set_passengers v*v
            set_entity_link ii
            update_attributes v*(r(attribute)d*(Id<3>))
            entity_event iB
            animate vB
            swing_animation v<2><3>v
            hurt_animation vf
            damage_event vr(damage_type)vv?(ddd)
            take_item_entity vvv
            set_camera v
            update_mob_effect vr(mob_effect)vvB
            remove_mob_effect vr(mob_effect)
            player_info_update {$ff*(Un%properties%?(UlKA)<4>bv?Cvb);$01*(Un%properties%);$10*(Uv);$0c*(U<4>b);$20*(U?C);$02*(U?(UlKA));$c0*(Uvb)}
            player_info_remove *U
            login ib*Ivvvbbb%spawn%bb
            respawn %spawn%B
            player_position vddddddffR
            player_rotation fbfb
            player_look_at <2>ddd{$00;$01v<2>}
            player_abilities Bff
            set_health fvf
            set_experience fvv
            cooldown Iv
            player_combat_kill vC
            set_default_spawn_position IPff
            container_set_content vv*TT
            container_set_slot vvsT
            container_set_data vss
            container_close v
            open_screen vr(menu)C
            mount_screen_open vvi
            set_held_slot v
            set_cursor_item T
            set_player_inventory vT
            sound %sound%<11>iiiffl
            sound_entity %sound%<11>vffl
            stop_sound {$00;$01<11>;$02I;$03<11>I}
            level_particles Ybbdddffffffv<3>
            level_event iPib
            explode dddfi?Y?%sound%*(Yffv)
            block_event PBBr(block)
            block_destruction vPB
            add_transient_block Pw
            set_time l*(r(world_clock)Vff)
            ticking_state fb
            ticking_step v
            game_event <14>f
            post_effects *I
            initialize_border ddddVvvv
            set_border_center dd
            set_border_lerp_size ddV
            set_border_size d
            set_border_warning_delay v
            set_border_warning_distance v
            resource_pack_push US'0123456789abcdef0123456789abcdef01234567'b?C
            resource_pack_pop ?U
            set_title_text C
            set_subtitle_text C
            set_action_bar_text C
            set_titles_animation iii
            clear_titles b
            system_chat Cb
            disguised_chat CQ
            player_chat vUv?MSll*({#0M;#3;#7})?C{#0;#1;#2A}Q
            tab_list CC
            boss_event U{#0Cf<7><5>B;#1;#2f;#3C;#4<7><5>;#5B}
            set_objective S{$00C<2>?N;$01;$02C<2>?N}
            set_display_objective <19>S
            set_score SSv?C?N
            reset_score S?S
            set_player_team S{$00%team%*S;$01;$02%team%;$03*S;$04*S}
            """.replace("%spawn%", spawn).replace("%properties%", properties).replace("%team%", team).replace("%sound%", sound);
        for (String line : table.split("\n")) PACKETS.put(line.substring(0, line.indexOf(' ')), line.substring(line.indexOf(' ') + 1));
    }

    static final String[] TEXTS = {
        "\"\"", "\"글\"", "{text:\"굵게\",bold:1b,color:\"#FF8800\",extra:[\"a\",{text:\"b\",italic:0b},{translate:\"key.jump\"}]}", "{text:\"\",extra:[\"그냥\",\"둘\"]}",
        "{translate:\"chat.type.text\",with:[\"x\",{text:\"y\",underlined:1b},{keybind:\"key.sneak\"}],fallback:\"없음\"}", "{score:{name:\"a\",objective:\"b\"},color:\"red\"}",
        "{selector:\"@a\",separator:\", \"}", "{text:\"누름\",click_event:{action:\"run_command\",command:\"/help\"},hover_event:{action:\"show_text\",value:[\"가\",{text:\"나\",bold:1b}]},insertion:\"끼움\",font:\"my:font\",shadow_color:-16711936}",
        "{text:\"아이템\",hover_event:{action:\"show_item\",id:\"minecraft:stone\",count:2,components:{\"minecraft:custom_name\":\"이름\"}}}"};
    static final String[] STYLES = {"{}", "{color:\"gold\",bold:1b}", "{italic:0b,strikethrough:1b,obfuscated:1b,insertion:\"a\"}"};

    /** 안에 글이나 바닐라가 고쳐 적는 NBT 가 들어서, 망가뜨린 바이트는 바닐라가 다시 적은 것으로 비교해야 하는 구성요소 */
    static final Set<String> REWRITTEN = Set.of("custom_name", "item_name", "lore", "can_place_on", "can_break", "attribute_modifiers", "use_remainder", "map_decorations", "charged_projectiles",
        "bundle_contents", "written_book_content", "trim", "debug_stick_state", "instrument", "provides_trim_material", "jukebox_playable", "recipes", "pot_decorations", "container",
        "sulfur_cube_content", "lock", "container_loot", "dispense_behavior", "painting/variant", "sign_text_front", "sign_text_back", "custom_data", "intangible_projectile");

    /** 구성요소마다 " | " 로 나눈 값. 영구 코덱의 SNBT 이거나, ~ 뒤에 통신 모양을 적은 글 */
    static final String COMPONENTS = """
        custom_data {} | {a:1b,b:[1.5d,"x",{c:3s}],d:[I;1,2],e:[L;5L],f:[B;1B,-2B],g:12345678901L,"키 이름":'따"옴표',h:-0.0f,i:1.0E10d,j:"줄\\n바꿈",k:1.0E-4d,l:123456.79f,true:1,"1a":'\\\\'}
        max_stack_size 1 | 99
        max_damage 1 | 250
        damage 0 | 17
        unbreakable {}
        use_effects {} | {can_sprint:1b,interact_vibrations:0b,speed_multiplier:1.0f}
        custom_name "이름" | {text:"굵게",bold:1b,color:"#FF8800",extra:["a",{text:"b",italic:0b}]} | {translate:"item.minecraft.stone",with:["x",{keybind:"key.jump"}]}
        minimum_attack_charge 0.5f
        damage_type "minecraft:spear" | ~r(damage_type)
        item_name "a" | {translate:"block.minecraft.stone",color:"red"}
        item_model "minecraft:stone" | "my:gun/m4_a1"
        lore [] | ["한 줄"] | ["한 줄",{text:"두 줄",color:"red"},""]
        rarity "common" | ~<4>
        enchantments {} | {"minecraft:sharpness":5,"minecraft:unbreaking":255} | ~*(r(enchantment)<255>)
        can_place_on {blocks:"minecraft:stone"} | [{blocks:"#minecraft:logs",state:{axis:"x"}},{blocks:["minecraft:furnace","minecraft:chest"],state:{facing:{min:"a",max:"b"},lit:{min:"c"}},nbt:'{a:1b,"b c":[1.5f]}',components:{"minecraft:custom_name":"이름","minecraft:damage":3},predicates:{"minecraft:damage":{durability:{min:1}},"minecraft:custom_name":{}}}]
        can_break {} | [{blocks:"minecraft:dirt"},{predicates:{"minecraft:custom_data":{a:1b}}}]
        attribute_modifiers [] | [{type:"minecraft:attack_damage",id:"minecraft:base_attack_damage",amount:7.0d,operation:"add_value",slot:"mainhand"},{type:"minecraft:max_health",id:"a:b",amount:-0.25d,operation:"add_multiplied_total",display:{type:"hidden"}},{type:"minecraft:armor",id:"c",amount:0.1d,operation:"add_multiplied_base",slot:"armor",display:{type:"override",value:{text:"설명",color:"gold"}}}]
        custom_model_data {} | {floats:[1.0f,0.1f],flags:[1b,0b],strings:["a","나"],colors:[16711680,-1]} | ~*f*b*S*i
        tooltip_display {} | {hide_tooltip:1b,hidden_components:["minecraft:enchantments","minecraft:damage"]} | {split_lines:0b} | ~bb*r(data_component_type)
        repair_cost 0 | 7
        creative_slot_lock ~
        enchantment_glint_override 1b | 0b
        intangible_projectile {}
        food {nutrition:4,saturation:2.4f} | {nutrition:0,saturation:0.0f,can_always_eat:1b}
        consumable {} | {consume_seconds:0.8f,animation:"drink",sound:"minecraft:entity.generic.drink",has_consume_particles:0b,on_consume_effects:[{type:"minecraft:apply_effects",effects:[{id:"minecraft:poison",duration:100,show_icon:1b},{id:"minecraft:speed",amplifier:200,duration:-1,ambient:1b,show_particles:0b,show_icon:1b,hidden_effect:{duration:5,show_icon:0b}}],probability:0.5f},{type:"minecraft:apply_effects",effects:[]},{type:"minecraft:remove_effects",effects:"minecraft:poison"},{type:"minecraft:clear_all_effects"},{type:"minecraft:teleport_randomly"},{type:"minecraft:teleport_randomly",diameter:3.0f,directional_particles:0b},{type:"minecraft:play_sound",sound:{sound_id:"my:sound",range:7.5f}}]}
        use_remainder {id:"minecraft:bowl"} | {id:"minecraft:potion",count:3,components:{"minecraft:potion_contents":{potion:"minecraft:swiftness"},"!minecraft:lore":{}}}
        use_cooldown {seconds:1.5f} | {seconds:0.1f,cooldown_group:"my:group"}
        damage_resistant {types:"#minecraft:is_fire"} | {types:["minecraft:lava","minecraft:cactus"]} | {types:"minecraft:lava"} | {types:[]}
        tool {rules:[]} | {rules:[{blocks:"#minecraft:mineable/pickaxe",speed:8.0f,correct_for_drops:1b},{blocks:"minecraft:cobweb"},{blocks:["minecraft:stone","minecraft:dirt"],correct_for_drops:0b}],default_mining_speed:2.0f,damage_per_block:0,can_destroy_blocks_in_creative:0b}
        weapon {} | {item_damage_per_attack:2,disable_blocking_for_seconds:5.0f}
        attack_range {} | {min_reach:1.0f,max_reach:4.5f,min_creative_reach:0.5f,max_creative_reach:6.0f,hitbox_margin:0.1f,mob_factor:0.5f}
        enchantable {value:10}
        equippable {slot:"head"} | {slot:"saddle",equip_sound:"minecraft:item.shears.snip",asset_id:"minecraft:diamond",camera_overlay:"minecraft:misc/pumpkinblur",allowed_entities:["minecraft:horse","minecraft:pig"],dispensable:0b,swappable:0b,damage_on_hurt:0b,equip_on_interact:1b,can_be_sheared:1b,shearing_sound:{sound_id:"my:shear"}}
        repairable {items:"#minecraft:planks"} | {items:"minecraft:diamond"}
        glider {}
        tooltip_style "my:style"
        death_protection {} | {death_effects:[{type:"minecraft:clear_all_effects"}]}
        blocks_attacks {} | {block_delay_seconds:0.25f,disable_cooldown_scale:0.0f,damage_reductions:[{base:1.0f,factor:0.5f,horizontal_blocking_angle:45.0f,type:"#minecraft:is_explosion"},{base:0.0f,factor:1.0f}],item_damage:{threshold:3.0f,base:1.0f,factor:1.0f},bypassed_by:"#minecraft:bypasses_shield",block_sound:"minecraft:item.shield.block",disabled_sound:"minecraft:item.shield.break"} | {damage_reductions:[]}
        piercing_weapon {} | {deals_knockback:0b,dismounts:1b,sound:"minecraft:item.shield.block",hit_sound:{sound_id:"my:hit"}}
        kinetic_weapon {} | {contact_cooldown_ticks:5,delay_ticks:2,dismount_conditions:{max_duration_ticks:3},knockback_conditions:{max_duration_ticks:0,min_speed:1.5f},damage_conditions:{max_duration_ticks:9,min_relative_speed:0.1f},forward_movement:0.5f,damage_multiplier:2.0f,sound:"minecraft:item.shield.block",hit_sound:"minecraft:item.shield.break"}
        attack_animation {} | {type:"stab",duration:10} | ~<3>v
        interact_animation {} | {type:"none"} | {duration:3}
        additional_trade_cost ~v
        block_transformer "minecraft:axe" | ~r(block_transformer)
        villager_food {nutrition:4}
        stored_enchantments {} | {"minecraft:mending":1}
        dye "red" | ~<16>
        dyed_color 16711680 | -1
        map_id 0 | 42
        map_decorations {} | {a:{type:"minecraft:player",x:1.5d,z:-2.0d,rotation:90.0f}}
        map_post_processing ~<2>
        charged_projectiles [] | [{id:"minecraft:arrow"},{id:"minecraft:firework_rocket",count:2,components:{"minecraft:fireworks":{flight_duration:3b}}}]
        bundle_contents [] | [{id:"minecraft:stone",count:64},{id:"minecraft:bundle",components:{"minecraft:bundle_contents":[{id:"minecraft:dirt"}]}}]
        potion_contents {} | {potion:"minecraft:strong_healing"} | {custom_color:-65536,custom_effects:[{id:"minecraft:speed",duration:200,show_icon:1b}],custom_name:"나"}
        potion_duration_scale 0.25f
        suspicious_stew_effects [] | [{id:"minecraft:saturation",duration:7},{id:"minecraft:blindness"}]
        writable_book_content {} | {pages:[{raw:"가"},{raw:"b",filtered:"*"}]}
        written_book_content {title:{raw:"제목"},author:"나"} | {title:{raw:"a",filtered:"b"},author:"c",generation:2,pages:[{raw:"쪽"},{raw:{text:"x",bold:1b},filtered:"y"}],resolved:1b}
        trim {material:"minecraft:gold",pattern:"minecraft:silence"} | {material:{palette_id:"my:pal",description:"재료"},pattern:{asset_id:"my:pat",description:{text:"무늬",bold:1b},decal:1b}}
        debug_stick_state {} | {"minecraft:oak_stairs":"facing"}
        entity_data {id:"minecraft:zombie",CustomName:"x",Health:5.0f} | {id:"minecraft:pig"}
        bucket_entity_data {} | {Age:3}
        block_entity_data {id:"minecraft:chest",Lock:"a"}
        instrument "minecraft:ponder_goat_horn" | {sound_event:"minecraft:item.shield.block",use_duration:7.0f,range:256.0f,description:"소리"} | {sound_event:{sound_id:"a:b"},use_duration:0.0f,range:1.0f,durability_damage:2,description:{translate:"c"}}
        provides_trim_material "minecraft:iron" | {palette_id:"my:pal",description:"재료"}
        ominous_bottle_amplifier 0 | 4
        jukebox_playable "minecraft:cat" | ~#0h(sound_event;I?f)C$41$20$00$00<16>
        provides_banner_patterns "#minecraft:pattern_item/creeper" | ["minecraft:creeper","minecraft:skull"] | "minecraft:skull"
        recipes [] | ["minecraft:stick","a:b"]
        lodestone_tracker {} | {target:{dimension:"minecraft:the_nether",pos:[I;1,-60,-30000000]},tracked:0b}
        firework_explosion {shape:"small_ball"} | {shape:"burst",colors:[1,2],fade_colors:[3],has_trail:1b,has_twinkle:1b}
        fireworks {} | {flight_duration:-56b,explosions:[{shape:"star"},{shape:"creeper",colors:[255]}]}
        profile {} | {name:"Notch"} | {id:[I;1,2,3,4]} | {id:[I;1,2,3,4],name:"abc"} | {name:"x",properties:[{name:"textures",value:"v",signature:"s"},{name:"b",value:""}],texture:"my:skin",cape:"my:cape",elytra:"my:ely",model:"slim"} | {model:"wide",id:[I;1,2,3,-4]}
        note_block_sound "my:sound"
        banner_patterns [] | [{pattern:"minecraft:creeper",color:"red"},{pattern:{asset_id:"my:p",translation_key:"k"},color:"black"}]
        base_color "blue" | ~<16>
        pot_decorations {} | {back:{id:"minecraft:brick"},front:{id:"minecraft:stone",count:2}} | {left:{id:"minecraft:brick"},right:{id:"minecraft:dirt"}}
        container [] | [{slot:0,item:{id:"minecraft:stone",count:64}},{slot:255,item:{id:"minecraft:dirt",components:{"minecraft:custom_name":"상자"}}}]
        block_state {} | {facing:"north",lit:"true"}
        bees [] | [{entity_data:{id:"minecraft:bee",Age:1},ticks_in_hive:5,min_ticks_in_hive:600}]
        sulfur_cube_content {id:"minecraft:stone"}
        lock {} | {items:"minecraft:stick",count:{min:2}}
        container_loot {loot_table:"minecraft:chests/simple_dungeon"} | {loot_table:"a:b",seed:123456789012L}
        break_sound "minecraft:entity.item.break" | {sound_id:"my:s"} | {sound_id:"my:s",range:3.0f}
        dispense_behavior "minecraft:default" | [{type:"minecraft:drop_item"}] | [{type:"minecraft:transform_block",transformer:"minecraft:honeycomb"},{type:"minecraft:drop_item"}] | []
        compostable {layers:1} | {layers:"my:layers"}
        cooking_fuel {burn_time:200,speed_multiplier:1.5f} | {burn_time:"a:b",speed_multiplier:"c:d"}
        brewing_fuel {uses:20,speed_multiplier:1.0f} | {uses:"a:b",speed_multiplier:"c:d"}
        mob_visibility {targeting_entity_types:"minecraft:zombie",visibility:0.5f} | {targeting_entity_types:["minecraft:zombie","minecraft:skeleton"],visibility:0.0f}
        villager/variant "minecraft:desert" | ~r(villager_type)
        wolf/variant ~r(wolf_variant)
        wolf/sound_variant ~r(wolf_sound_variant)
        wolf/collar ~<16>
        fox/variant ~<2>
        salmon/size ~<3>
        parrot/variant ~<5>
        tropical_fish/pattern "clayfish" | "sunstreak" | ~<1282>
        tropical_fish/base_color ~<16>
        tropical_fish/pattern_color ~<16>
        mooshroom/variant ~<2>
        rabbit/variant "evil" | ~<6>
        pig/variant ~r(pig_variant)
        pig/sound_variant ~r(pig_sound_variant)
        cow/variant ~r(cow_variant)
        cow/sound_variant ~r(cow_sound_variant)
        chicken/variant ~r(chicken_variant)
        chicken/sound_variant ~r(chicken_sound_variant)
        zombie_nautilus/variant ~r(zombie_nautilus_variant)
        frog/variant ~r(frog_variant)
        horse/variant ~<7>
        painting/variant "minecraft:kebab" | ~#0#3#2I?C?C | ~r(painting_variant)
        llama/variant ~<4>
        axolotl/variant ~<5>
        cat/variant ~r(cat_variant)
        cat/sound_variant ~r(cat_sound_variant)
        cat/collar ~<16>
        sheep/color ~<16>
        shulker/color ~<16>
        provides_pottery_pattern ~r(decorated_pot_pattern)
        sign_text_front {messages:["","","",""],color:"black",has_glowing_text:0b} | {messages:["가",{text:"b",bold:1b},"",""],filtered_messages:["*","","",""],color:"red",has_glowing_text:1b}
        sign_text_back {messages:["a","b","c","d"],filtered_messages:["a","b","c","d"]}
        waxed {}
        cushion/color ~<16>
        """;
}
