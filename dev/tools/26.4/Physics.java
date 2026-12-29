import net.minecraft.world.item.Items;
import net.minecraft.world.level.block.Blocks;  // 같은 폴더의 도구와 이름이 겹쳐 콕 집어 가져온다
import com.mojang.authlib.GameProfile;
import java.io.*;
import java.lang.reflect.Field;
import java.nio.file.*;
import java.util.*;
import java.util.function.*;
import java.util.stream.Stream;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.gui.Gui;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.player.*;
import net.minecraft.client.resources.sounds.SoundInstance;
import net.minecraft.client.sounds.*;
import net.minecraft.client.tutorial.Tutorial;
import net.minecraft.core.*;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.particles.ParticleOptions;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.game.*;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.sounds.*;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.RandomSource;
import net.minecraft.world.*;
import net.minecraft.world.effect.*;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.ai.attributes.*;
import net.minecraft.world.entity.player.Input;
import net.minecraft.world.entity.projectile.FireworkRocketEntity;
import net.minecraft.world.item.*;
import net.minecraft.world.item.enchantment.*;
import net.minecraft.world.item.enchantment.effects.AddValue;
import net.minecraft.world.level.*;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.piston.PistonMovingBlockEntity;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.border.WorldBorder;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.phys.*;
import net.minecraft.world.phys.shapes.*;
import net.minecraft.world.damagesource.DamageSources;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.level.chunk.*;
import net.minecraft.world.level.chunk.status.ChunkStatus;

// dev/tools/oracle.sh Physics build/physics/ticks.bin
public class Physics {
    // 플레이어는 정상 생성하고 화면과 네트워크 등은 필요한 필드만 채운다.
    static <T> T empty(Class<T> type) throws Exception {
        var unsafe = Class.forName("sun.misc.Unsafe");
        Field field = unsafe.getDeclaredField("theUnsafe");
        field.setAccessible(true);
        return type.cast(unsafe.getMethod("allocateInstance", Class.class).invoke(field.get(null), type));
    }
    static void set(Class<?> type, Object target, String name, Object value) throws Exception {
        Field field = type.getDeclaredField(name);
        field.setAccessible(true);
        field.set(target, value);
    }
    static void option(Options opt, String name, Object value) throws Exception {
        var item = empty(OptionInstance.class);
        set(OptionInstance.class, item, "value", value);
        set(Options.class, opt, name, item);
    }
    static class Quiet extends SoundManager {
        Quiet() { super(null); }
        @Override public SoundEngine.PlayResult play(SoundInstance sound) { return SoundEngine.PlayResult.NOT_STARTED; }
    }
    static class Wire extends ClientPacketListener {
        List<Packet<?>> packets;
        Wire() { super(null, null, null); }
        @Override public boolean hasClientLoaded() { return true; }
        @Override public GameProfile getLocalGameProfile() { return new GameProfile(new UUID(0, 1), "physics"); }
        @Override public void send(Packet<?> packet) { packets.add(packet); }
    }
    static class World extends ClientLevel {
        Map<Long, BlockState> blocks;
        List<AABB> boxes;
        long time;
        int nextId;
        Player hit;
        PistonMovingBlockEntity piston;
        LevelChunk chunk;
        @Override public ChunkAccess getChunk(int x, int z, ChunkStatus status, boolean load) { return chunk; }
        @Override public boolean isRainingAt(BlockPos pos) { return false; }
        World() { super(null, null, null, null, 0, 0, null, 0); }
        @Override public boolean isClientSide() { return true; }
        @Override public int getMinY() { return -64; }
        @Override public int getHeight() { return 384; }
        @Override public long getGameTime() { return time; }
        @Override public BlockGetter getChunkForCollisions(int x, int z) { return this; }
        @Override public boolean hasChunk(int x, int z) { return true; }
        @Override public BlockState getBlockState(BlockPos p) { return blocks.getOrDefault(p.asLong(), Blocks.AIR.defaultBlockState()); }
        @Override public FluidState getFluidState(BlockPos p) { return getBlockState(p).getFluidState(); }
        @Override public boolean containsAnyLiquid(AABB area) {
            // 기본 구현은 청크 팔레트를 직접 읽으므로 같은 범위를 생성한 배치에서 조회한다.
            for (var cell : BlockPos.betweenClosed(BlockPos.containing(area.getMinPosition()), BlockPos.containing(area.getMaxPosition())))
                if (!getFluidState(cell).isEmpty()) return true;
            return false;
        }
        @Override public BlockEntity getBlockEntity(BlockPos p) {
            return piston != null && piston.getBlockPos().equals(p) ? piston : null;
        }
        @Override public List<Entity> getEntities(Entity e, AABB area, Predicate<? super Entity> test) {
            return hit != null && area.intersects(hit.getBoundingBox()) && test.test(hit) ? List.of(hit) : List.of();
        }
        @Override public List<VoxelShape> getEntityCollisions(Entity e, AABB area) {
            if (boxes.isEmpty() || area.getSize() < 1e-7) return List.of();
            var query = area.inflate(1e-7);
            return boxes.stream().filter(query::intersects).map(Shapes::create).toList();
        }
        @Override public void playLocalSound(double x, double y, double z, SoundEvent s, SoundSource source, float v, float p, boolean delay) {}
        @Override public void addParticle(ParticleOptions p, double x, double y, double z, double a, double b, double c) {}
    }
    static class Player extends LocalPlayer {
        Player(Minecraft mc, World world, Wire wire) throws Exception {
            super(mc, world, wire, null, null, Input.EMPTY, false, null, null);
            setId(++world.nextId);
            set(LocalPlayer.class, this, "ambientSoundHandlers", List.of());
            input = new KeyboardInput(mc.options);
        }
        @Override protected boolean isControlledCamera() { return true; }
        @Override public GameType gameMode() { return minecraft == null ? GameType.SURVIVAL : minecraft.gameMode.getPlayerMode(); }
        // 상대의 피해 처리는 서버 몫이다. 반동은 checkAutoSpinAttack이 적용한다.
        @Override protected void doAutoAttackOnTouch(LivingEntity target) {}
        void spin(boolean enabled) { if (isAutoSpinAttack() != enabled) setLivingEntityFlag(4, enabled); }
    }
    static Minecraft mc;
    static Wire wire;
    static KeyMapping[] keys = new KeyMapping[7];
    static void setup() throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var registries = VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(registries).forEach(DataComponentInitializers.PendingComponents::apply);
        var packs = ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        try (var resources = new MultiPackResourceManager(PackType.SERVER_DATA, packs.openAllSelected())) {
            TagLoader.loadTagsForExistingRegistries(resources, RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY)).forEach(tags -> tags.apply());
        }
        if (!Blocks.LADDER.defaultBlockState().is(net.minecraft.tags.BlockTags.CLIMBABLE)
            || !Blocks.WATER.defaultBlockState().getFluidState().is(net.minecraft.tags.FluidTags.WATER)) throw new AssertionError("태그 누락");
        Stubs.fill();
        mc = empty(Minecraft.class);
        set(Minecraft.class, null, "instance", mc);
        set(Minecraft.class, mc, "options", empty(Options.class));
        set(Minecraft.class, mc, "gui", empty(Gui.class));
        set(Minecraft.class, mc, "tutorial", new Tutorial(mc, mc.options));
        set(Minecraft.class, mc, "soundManager", empty(Quiet.class));
        String[] names = {"keyUp", "keyDown", "keyLeft", "keyRight", "keyJump", "keyShift", "keySprint"};
        for (int i = 0; i < names.length; i++) set(Options.class, mc.options, names[i], keys[i] = empty(KeyMapping.class));
        wire = empty(Wire.class);
        wire.packets = new ArrayList<>();
        mc.gameMode = new MultiPlayerGameMode(mc, wire);
    }
    static World world() throws Exception {
        var world = empty(World.class);
        set(Level.class, world, "random", RandomSource.create(17));
        set(Level.class, world, "soundSeedGenerator", world.getRandom());
        set(Level.class, world, "damageSources", empty(DamageSources.class));
        set(Level.class, world, "registryAccess", RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY));  // 발소리(BlockSoundSet)를 찾다 멈추지 않게. 없는 소리로 나온다
        set(ClientLevel.class, world, "minecraft", mc);
        set(ClientLevel.class, world, "tickRateManager", new TickRateManager());
        set(ClientLevel.class, world, "worldBorder", new WorldBorder());
        set(ClientLevel.class, world, "environmentAttributes", EnvironmentAttributeSystem.builder().build());
        // hasFluid는 건너뛰기용 힌트라 항상 직접 getFluidState를 조회하게 한다.
        world.chunk = empty(LevelChunk.class);
        var sections = new LevelChunkSection[world.getSectionsCount()];
        var section = empty(LevelChunkSection.class);
        set(LevelChunkSection.class, section, "fluidCount", (short)1);
        Arrays.fill(sections, section);
        set(ChunkAccess.class, world.chunk, "levelHeightAccessor", world);
        set(ChunkAccess.class, world.chunk, "sections", sections);
        world.blocks = new HashMap<>();
        world.boxes = new ArrayList<>();
        mc.level = world;
        return world;
    }

    static int mask(Input k) {
        return (k.forward() ? 1 : 0) | (k.backward() ? 2 : 0) | (k.left() ? 4 : 0) | (k.right() ? 8 : 0)
             | (k.jump() ? 16 : 0) | (k.shift() ? 32 : 0) | (k.sprint() ? 64 : 0);
    }
    static void vec(DataOutput out, Vec3 v) throws IOException {
        out.writeDouble(v.x); out.writeDouble(v.y); out.writeDouble(v.z);
    }
    static void packet(DataOutput out, Packet<?> packet) throws IOException {
        if (packet instanceof ServerboundPlayerInputPacket p) {
            out.writeByte(0);
            out.writeByte(mask(p.input()));
        } else if (packet instanceof ServerboundPlayerCommandPacket p) {
            if (p.getId() != mc.player.getId() || p.getData() != 0) throw new AssertionError(packet);
            out.writeByte(switch (p.getAction()) {
                case START_SPRINTING -> 1;
                case STOP_SPRINTING -> 2;
                case START_FALL_FLYING -> 3;
                default -> throw new AssertionError(p.getAction());
            });
        } else if (packet instanceof ServerboundPlayerAbilitiesPacket p) {
            out.writeByte(4);
            out.writeBoolean(p.isFlying());
        } else if (packet instanceof ServerboundMovePlayerPacket p) {
            out.writeByte(5 + (p.hasPosition() ? 1 : 0) + (p.hasRotation() ? 2 : 0));
            out.writeByte((p.isOnGround() ? 1 : 0) | (p.horizontalCollision() ? 2 : 0));
            if (p.hasPosition()) vec(out, new Vec3(p.getX(0), p.getY(0), p.getZ(0)));
            if (p.hasRotation()) { out.writeFloat(p.getYRot(0)); out.writeFloat(p.getXRot(0)); }
        } else throw new AssertionError(packet);
    }
    static int flags(Player p) {
        return (p.onGround() ? 1 : 0) | (p.horizontalCollision ? 2 : 0) | (p.verticalCollision ? 4 : 0)
             | (p.minorHorizontalCollision ? 8 : 0) | (p.isSprinting() ? 16 : 0) | (p.isSwimming() ? 32 : 0)
             | (p.isFallFlying() ? 64 : 0) | (p.getAbilities().flying ? 128 : 0) | (p.isInWater() ? 256 : 0)
             | (p.isInLava() ? 512 : 0) | (p.isAutoSpinAttack() ? 1024 : 0) | (p.isCrouching() ? 2048 : 0)
             | (p.isUnderWater() ? 4096 : 0) | (p.isInPowderSnow ? 8192 : 0);
    }
    static void effect(Player p, Holder<MobEffect> type, int level) {
        if (level != 0) p.getActiveEffectsMap().put(type, new MobEffectInstance(type, 1000, level - 1));
    }
    static void launch(Player p, float strength) {
        // 서버가 지정한 강도만 주입하고 발사 방향과 지상 도약은 TridentItem에서 구한다.
        var stack = new ItemStack(Items.TRIDENT);
        var cost = Enchantment.constantCost(1);
        var enchantment = Enchantment.enchantment(Enchantment.definition(HolderSet.direct(BuiltInRegistries.ITEM.wrapAsHolder(Items.TRIDENT)),
            1, 1, cost, cost, 1, EquipmentSlotGroup.HAND))
            .withSpecialEffect(EnchantmentEffectComponents.TRIDENT_SPIN_ATTACK_STRENGTH, new AddValue(LevelBasedValue.constant(strength)))
            .build(Identifier.withDefaultNamespace("physics_test"));
        stack.enchant(Holder.direct(enchantment), 1);
        if (!Items.TRIDENT.releaseUsing(stack, p.level(), p, stack.getUseDuration(p) - 20)) throw new AssertionError("급류 발사 실패");
    }
    record Fill(int x, int y, int z, int xx, int yy, int zz, BlockState state) {}
    static class Frame {
        int keys, food = 20, flags, jumpBoost, levitation, spin;
        float yaw, pitch, strength;
        Vec3 velocity;
        double otherX, otherZ;
        void impulse(boolean add, double x, double y, double z) {
            flags |= add ? 64 : 32;
            velocity = new Vec3(x, y, z);
        }
    }
    static final int USING = 1, SLOW = 2, BLIND = 4, DOLPHIN = 8, ROCKET = 16, SPIN = 128, PUSH = 256, WEAVING = 512, HIT = 1024;
    static final int LAUNCH = 2048;
    static final int GROUND = 1, MAY_FLY = 2, FLYING = 4, SPECTATOR = 8, AUTO = 16, GLIDER = 32, BOOTS = 64, DOUBLE = 128, PISTON = 256;
    static final int FORWARD = 1, LEFT = 4, JUMP = 16, SHIFT = 32, SPRINT = 64;
    static final List<Scenario> cases = new ArrayList<>();
    static class Scenario {
        List<Fill> fills = new ArrayList<>();
        List<AABB> boxes = new ArrayList<>();
        Map<Holder<Attribute>, Double> attributes = new HashMap<>();
        String name;
        Frame[] frames;
        Vec3 pos = new Vec3(0.5, 1, 0.5);
        int init = GROUND | DOUBLE;
        float flySpeed = 0.05f;
        double border = WorldBorder.MAX_SIZE;
        Predicate<Player> observed;
        Scenario(String name, int ticks) {
            this.name = name;
            frames = new Frame[ticks];
            Arrays.setAll(frames, i -> new Frame());
            fill(-32, 0, -32, 32, 0, 32, Blocks.STONE);
            cases.add(this);
        }
        Scenario fill(int x, int y, int z, int xx, int yy, int zz, Block block) {
            return fill(x, y, z, xx, yy, zz, block.defaultBlockState());
        }
        Scenario fill(int x, int y, int z, int xx, int yy, int zz, BlockState state) {
            fills.add(new Fill(x, y, z, xx, yy, zz, state));
            return this;
        }
        Scenario air(double x, double y, double z) {
            pos = new Vec3(x, y, z);
            init &= ~GROUND;
            return this;
        }
        Scenario script(BiConsumer<Integer, Frame> action) {
            for (int i = 0; i < frames.length; i++) action.accept(i, frames[i]);
            return this;
        }
        Scenario hold(int keys) { return script((i, f) -> f.keys = keys); }
        Scenario expect(Predicate<Player> observed) { this.observed = observed; return this; }
        Scenario attr(Holder<Attribute> type, double value) {
            attributes.put(type, value);
            return this;
        }

        void run(DataOutput out) throws Exception {
            World level = world();
            out.writeUTF(name);
            out.writeInt(frames.length);
            out.writeInt(fills.size());
            for (Fill b : fills) {
                for (int n : new int[]{b.x,b.y,b.z,b.xx,b.yy,b.zz,Block.getId(b.state)}) out.writeInt(n);
                for (var p : BlockPos.betweenClosed(b.x,b.y,b.z,b.xx,b.yy,b.zz)) level.blocks.put(p.asLong(), b.state);
            }
            level.boxes = boxes;
            out.writeInt(boxes.size());
            for (AABB b : boxes) {
                out.writeDouble(b.minX); out.writeDouble(b.minY); out.writeDouble(b.minZ);
                out.writeDouble(b.maxX); out.writeDouble(b.maxY); out.writeDouble(b.maxZ);
            }
            var bounds = level.getWorldBorder();
            bounds.setSize(border);
            out.writeDouble(bounds.getMinX()); out.writeDouble(bounds.getMinZ());
            out.writeDouble(bounds.getMaxX()); out.writeDouble(bounds.getMaxZ());
            option(mc.options, "autoJump", (init & AUTO) != 0);
            option(mc.options, "sprintWindow", (init & DOUBLE) != 0 ? 7 : 0);
            Player p = new Player(mc, level, wire);
            mc.player = p;
            mc.gameMode.setLocalMode((init & SPECTATOR) != 0 ? GameType.SPECTATOR : (init & MAY_FLY) != 0 ? GameType.CREATIVE : GameType.SURVIVAL, null);
            p.getAbilities().mayfly = (init & MAY_FLY) != 0;
            p.getAbilities().flying = (init & FLYING) != 0;
            p.getAbilities().setFlyingSpeed(flySpeed);
            if ((init & GLIDER) != 0) p.setItemSlot(EquipmentSlot.CHEST, new ItemStack(Items.ELYTRA));
            if ((init & BOOTS) != 0) p.setItemSlot(EquipmentSlot.FEET, new ItemStack(Items.LEATHER_BOOTS));
            p.setItemInHand(InteractionHand.MAIN_HAND, new ItemStack(Items.BOW));
            set(FirstPersonHandsAndItems.class, p.firstPersonHandsAndItems(), "mainHandItem", p.getMainHandItem());
            vec(out, pos);
            out.writeInt(init);
            out.writeFloat(flySpeed);
            for (var a : List.of(Attributes.MOVEMENT_SPEED, Attributes.SNEAKING_SPEED, Attributes.JUMP_STRENGTH,
                    Attributes.STEP_HEIGHT, Attributes.GRAVITY, Attributes.SCALE, Attributes.WATER_MOVEMENT_EFFICIENCY,
                    Attributes.MOVEMENT_EFFICIENCY, Attributes.AIR_DRAG_MODIFIER, Attributes.FRICTION_MODIFIER, Attributes.BOUNCINESS)) {
                if (attributes.containsKey(a)) p.getAttribute(a).setBaseValue(attributes.get(a));
                out.writeDouble(p.getAttributeValue(a));
            }
            if ((init & PISTON) != 0) {
                // 반쯤 이동한 피스톤의 블록 엔티티가 계산한 월드 좌표 충돌 상자를 넘긴다.
                var cell = new BlockPos(0, 1, 3);
                level.piston = new PistonMovingBlockEntity(cell, level.getBlockState(cell), Blocks.STONE.defaultBlockState(),
                    Direction.NORTH, true, false);
                set(PistonMovingBlockEntity.class, level.piston, "progress", .5f);
                var shape = level.piston.getCollisionShape(level, cell).move(cell).toAabbs();
                out.writeInt(cell.getX()); out.writeInt(cell.getY()); out.writeInt(cell.getZ());
                out.writeInt(shape.size());
                for (AABB b : shape) {
                    out.writeDouble(b.minX); out.writeDouble(b.minY); out.writeDouble(b.minZ);
                    out.writeDouble(b.maxX); out.writeDouble(b.maxY); out.writeDouble(b.maxZ);
                }
            }
            p.refreshDimensions();
            p.setPos(pos);
            p.setOnGround((init & GROUND) != 0);
            FireworkRocketEntity rocket = null;
            Player other = null;
            for (Frame f : frames) {
                level.time++;
                wire.packets.clear();
                out.writeFloat(f.yaw); out.writeFloat(f.pitch);
                out.writeByte(f.keys); out.writeByte(f.food);
                out.writeInt(f.flags);
                out.writeByte(f.jumpBoost); out.writeByte(f.levitation); out.writeByte(f.spin);
                for (int i = 0; i < keys.length; i++) keys[i].setDown((f.keys & (1 << i)) != 0);
                p.setYRot(f.yaw); p.setXRot(f.pitch);
                p.getFoodData().setFoodLevel(f.food);
                p.spin((f.flags & SPIN) != 0);
                if (f.spin != 0) p.startAutoSpinAttack(f.spin, 8, new ItemStack(Items.TRIDENT));
                if ((f.flags & USING) != 0) p.startUsingItem(InteractionHand.MAIN_HAND);
                else if (p.isUsingItem()) p.stopUsingItem();
                p.getActiveEffectsMap().clear();
                effect(p, MobEffects.SLOW_FALLING, (f.flags & SLOW) != 0 ? 1 : 0);
                effect(p, MobEffects.BLINDNESS, (f.flags & BLIND) != 0 ? 1 : 0);
                effect(p, MobEffects.DOLPHINS_GRACE, (f.flags & DOLPHIN) != 0 ? 1 : 0);
                effect(p, MobEffects.WEAVING, (f.flags & WEAVING) != 0 ? 1 : 0);
                effect(p, MobEffects.JUMP_BOOST, f.jumpBoost);
                effect(p, MobEffects.LEVITATION, f.levitation);
                if (f.velocity != null) {
                    vec(out, f.velocity);
                    if ((f.flags & 32) != 0) p.setDeltaMovement(f.velocity);
                    else p.pushFromExplosion(f.velocity);
                }
                if ((f.flags & (PUSH | HIT)) != 0 && other == null) other = new Player(mc, level, wire);
                level.hit = (f.flags & HIT) != 0 ? other : null;
                if (level.hit != null) level.hit.setPos(p.position());
                if ((f.flags & PUSH) != 0) {
                    out.writeDouble(f.otherX); out.writeDouble(f.otherZ);
                    other.setPos(f.otherX, p.getY(), f.otherZ);
                    other.push(p);
                }
                if ((f.flags & ROCKET) != 0) {
                    if (rocket == null) {
                        rocket = new FireworkRocketEntity(level, new ItemStack(Items.FIREWORK_ROCKET), p);
                        rocket.setId(++level.nextId);
                    }
                    rocket.commonTick();
                    rocket.tick();
                }
                if ((f.flags & LAUNCH) != 0) {
                    out.writeFloat(f.strength);
                    launch(p, f.strength);
                }
                p.commonTick();
                p.tick();
                p.sendChanges();
                if (observed != null && observed.test(p)) observed = null;
                vec(out, p.position()); vec(out, p.getDeltaMovement());
                out.writeDouble(p.fallDistance);
                out.writeFloat(p.getYRot()); out.writeFloat(p.getXRot());
                out.writeInt(flags(p));
                out.writeByte(p.getPose().id());
                out.writeByte(wire.packets.size());
                for (var packet : wire.packets) packet(out, packet);
            }
            if (observed != null) throw new AssertionError("목표 동작이 발생하지 않음");
        }
    }

    static void scripted() {
        new Scenario("still", 46).script((i, f) -> { if (i >= 5) f.yaw = 45; });
        new Scenario("double-tap", 48).expect(p -> p.isSprinting() && !p.input.keyPresses.sprint()).script((i, f) -> {
            if (i != 3) f.keys = FORWARD;
            if (i >= 16) f.food = 6;
            if (i > 26) { f.keys |= SPRINT; f.food = 20; f.flags = i < 31 ? BLIND : 0; }
        });
        new Scenario("jump-delay", 80).hold(FORWARD | SPRINT | JUMP).attr(Attributes.JUMP_STRENGTH, 0.22);
        new Scenario("sneak-bow", 72).hold(FORWARD | LEFT).script((i, f) -> {
            if (i > 12 && i < 60) f.keys |= SHIFT;
            if (i > 24 && i < 49) f.flags = USING;
        }).attr(Attributes.SNEAKING_SPEED, 0.54);
        new Scenario("edge", 58).hold(FORWARD | SHIFT).fill(-10, 0, 3, 10, 0, 18, Blocks.AIR)
            .expect(p -> p.isCrouching() && p.onGround() && p.getZ() > 3 && p.getZ() == p.zo);
        new Scenario("step", 60).hold(FORWARD).fill(-3, 1, 3, 3, 1, 3, Blocks.OAK_SLAB)
            .fill(-3, 1, 4, 3, 1, 7, Blocks.STONE).expect(p -> p.getY() == 2 && p.onGround());
        new Scenario("stairs", 40).hold(FORWARD)
            .fill(-1, 1, 3, 1, 1, 3, Blocks.OAK_STAIRS.defaultBlockState().setValue(StairBlock.FACING, Direction.SOUTH))
            .fill(-1, 1, 4, 1, 1, 10, Blocks.STONE).expect(p -> p.getY() == 2 && p.onGround());
        new Scenario("tall-step", 50).hold(FORWARD).fill(-2, 1, 3, 2, 1, 6, Blocks.STONE).attr(Attributes.STEP_HEIGHT, 1.1)
            .expect(p -> p.getY() == 2 && p.onGround());
        new Scenario("auto-jump", 52).expect(p -> p.input.keyPresses.jump()).hold(FORWARD).fill(-2, 1, 3, 2, 1, 6, Blocks.STONE).init |= AUTO;
        new Scenario("minor-wall", 70).expect(p -> p.minorHorizontalCollision).hold(FORWARD | SPRINT).fill(1, 1, -1, 1, 4, 26, Blocks.STONE)
            .script((i, f) -> f.yaw = -5.5f);
        new Scenario("corner", 46).hold(FORWARD | LEFT).fill(4, 1, 1, 4, 3, 7, Blocks.STONE).fill(1, 1, 4, 7, 3, 4, Blocks.STONE);
        new Scenario("eject", 15).fill(0, 1, 0, 0, 2, 0, Blocks.STONE);
        new Scenario("crawl", 64).expect(p -> p.isVisuallyCrawling()).hold(FORWARD).fill(-3, 2, -4, 3, 2, 2, Blocks.STONE);
        new Scenario("low-roof", 48).hold(FORWARD).fill(-3, 2, -4, 3, 2, 2, Blocks.OAK_SLAB.defaultBlockState()
            .setValue(SlabBlock.TYPE, net.minecraft.world.level.block.state.properties.SlabType.TOP));
        new Scenario("scale", 45).hold(LEFT | FORWARD).attr(Attributes.SCALE, 0.675).attr(Attributes.MOVEMENT_SPEED, 0.16)
            .fill(4, 1, -2, 4, 3, 12, Blocks.STONE);
        new Scenario("border", 54).hold(FORWARD | SPRINT).border = 10;
        new Scenario("entity-wall", 32).hold(FORWARD).boxes.add(new AABB(-2, 1, 3.25, 2, 3, 3.75));
        new Scenario("moving-piston", 32).expect(p -> p.horizontalCollision).hold(FORWARD).fill(0, 1, 3, 0, 1, 3, Blocks.MOVING_PISTON).init |= PISTON;
        new Scenario("entity-push", 30).expect(p -> p.getX() > 0.5 && p.getZ() < 0.5).script((i, f) -> {
            if (i == 1 || i == 9) { f.flags = PUSH; f.otherX = 0.25; f.otherZ = 0.6; }
        });
        new Scenario("knockback-explosion", 64).script((i, f) -> {
            if (i == 3) f.impulse(false, 0.38, 0.4, -0.07);
            if (i == 8) f.impulse(true, -0.69, 0.92, 0.23);
        });
        new Scenario("levitate-slow-fall", 90).hold(FORWARD).script((i, f) -> {
            if (i < 28) f.levitation = 3;
            if (i >= 36) f.flags = SLOW;
        });
        new Scenario("jump-boost", 60).hold(JUMP | FORWARD).script((i, f) -> f.jumpBoost = 2);
        new Scenario("drag-friction", 70).hold(FORWARD | JUMP).attr(Attributes.FRICTION_MODIFIER, 0.7)
            .attr(Attributes.AIR_DRAG_MODIFIER, 1.7).attr(Attributes.GRAVITY, 0.052);
        new Scenario("ice", 63).fill(-2, 0, -1, 2, 0, 32, Blocks.BLUE_ICE).script((i, f) -> f.keys = i < 23 ? FORWARD : 0);
        new Scenario("slime", 68).expect(p -> p.getDeltaMovement().y > 0).air(.5, 11, .5).fill(-1, 0, -1, 1, 0, 1, Blocks.SLIME_BLOCK);
        new Scenario("bed", 68).expect(p -> p.getDeltaMovement().y > 0).air(.5, 10, .5).fill(0, 1, 0, 0, 1, 0, Blocks.BED.red());
        new Scenario("bounciness", 60).air(.5, 8, .5).attr(Attributes.BOUNCINESS, 0.76);
        new Scenario("honey-slide", 40).air(1.24, 8, .5).fill(0, 1, 0, 0, 9, 0, Blocks.HONEY_BLOCK)
            .expect(p -> p.getY() < 7 && !p.onGround() && p.fallDistance < .2);  // 26.4 는 블록 효과 다음에 이번 틱에 내려온 만큼을 더한다
        new Scenario("honey-jump", 38).air(.5, 1, .5).hold(JUMP).fill(-1, 0, -1, 1, 0, 1, Blocks.HONEY_BLOCK);
        new Scenario("soul-sand", 50).hold(FORWARD).fill(-3, 0, 1, 3, 0, 13, Blocks.SOUL_SAND);
        new Scenario("soul-speed", 50).hold(FORWARD).fill(-3, 0, 1, 3, 0, 13, Blocks.SOUL_SAND)
            .attr(Attributes.MOVEMENT_EFFICIENCY, 1).attr(Attributes.MOVEMENT_SPEED, .15);
        new Scenario("web", 80).hold(FORWARD).fill(-2, 1, 2, 2, 2, 2, Blocks.COBWEB)
            .script((i, f) -> { if (i >= 36) f.flags |= WEAVING; });
        new Scenario("berry", 48).hold(FORWARD).fill(-2, 1, 2, 2, 1, 4, Blocks.SWEET_BERRY_BUSH);
        new Scenario("powder", 64).air(.5, 8, .5).fill(-1, 1, -1, 1, 2, 1, Blocks.POWDER_SNOW)
            .script((i, f) -> { if (i >= 30) f.keys = JUMP; });
        new Scenario("boots", 52).air(.5, 3, .5).fill(-1, 1, -1, 1, 2, 1, Blocks.POWDER_SNOW)
            .script((i, f) -> { if (i >= 25) f.keys = SHIFT; }).init |= BOOTS;
        new Scenario("scaffold", 60).fill(0, 1, 0, 0, 4, 0, Blocks.SCAFFOLDING)
            .script((i, f) -> f.keys = i < 32 ? JUMP : SHIFT).expect(p -> p.getY() > 5);
        new Scenario("vine", 48).fill(0, 1, 1, 0, 7, 1, Blocks.STONE)
            .fill(0, 1, 0, 0, 7, 0, Blocks.VINE.defaultBlockState().setValue(VineBlock.SOUTH, true))
            .script((i, f) -> f.keys = i < 32 ? FORWARD : SHIFT).expect(p -> p.getY() > 3 && p.horizontalCollision);
        new Scenario("ladder-trapdoor", 44).expect(p -> p.getY() > 4.2).fill(0, 1, 0, 0, 3, 0, Blocks.LADDER)
            .fill(0, 4, 0, 0, 4, 0, Blocks.OAK_TRAPDOOR.defaultBlockState().setValue(TrapDoorBlock.OPEN, true)
                .setValue(TrapDoorBlock.FACING, Blocks.LADDER.defaultBlockState().getValue(LadderBlock.FACING)))
            .script((i, f) -> f.keys = i < 28 ? JUMP : SHIFT);
        new Scenario("lava", 60).fill(-2, 1, -1, 2, 3, 8, Blocks.LAVA).hold(FORWARD | JUMP);
        new Scenario("shallow-water", 60).hold(FORWARD | SPRINT).fill(-2, 1, -1, 2, 1, 8, Blocks.WATER);
        new Scenario("water", 85).fill(-6, 1, -6, 6, 5, 22, Blocks.WATER).expect(Player::isSwimming)
            .attr(Attributes.WATER_MOVEMENT_EFFICIENCY, .61).script((i, f) -> {
                f.keys = FORWARD | SPRINT | (i < 12 ? JUMP : i > 45 ? SHIFT : 0);
                f.pitch = i < 40 ? -13 : 12;
                if (i >= 36) f.flags |= DOLPHIN;
            });
        new Scenario("flow", 48).expect(p -> p.getZ() > 1).fill(-2, 1, -1, 2, 1, 0, Blocks.WATER)
            .fill(-2, 1, 1, 2, 1, 1, Blocks.WATER.defaultBlockState().setValue(LiquidBlock.LEVEL, 4));
        for (boolean down : new boolean[]{true, false})
            new Scenario("bubble-" + down, 52).air(.5, down ? 6 : 1, .5)
                .expect(p -> down ? p.getDeltaMovement().y < -0.2 : p.getY() > 7)
                .fill(-1, 1, -1, 1, 6, 1, Blocks.BUBBLE_COLUMN.defaultBlockState().setValue(BubbleColumnBlock.DRAG_DOWN, down));
        var creative = new Scenario("creative-toggle", 80).script((i, f) -> {
            f.keys = FORWARD | SPRINT;
            if (i == 1 || (i >= 4 && i < 21) || i == 39 || i == 42) f.keys |= JUMP;
            if (i >= 25 && i < 33) f.keys |= SHIFT;
        });
        creative.init |= MAY_FLY;
        creative.flySpeed = 0.077f;
        new Scenario("creative-land", 48).air(.5, 4, .5).hold(SHIFT).init |= MAY_FLY | FLYING;
        new Scenario("spectator", 50).hold(FORWARD | SPRINT).fill(-2, 1, 3, 2, 3, 4, Blocks.STONE).init |= MAY_FLY | SPECTATOR;
        new Scenario("glide", 81).expect(p -> p.isFallFlying() && p.getDeltaMovement().length() > 1).air(.5, 54, .5).script((i, f) -> {
            f.yaw = i * 1.2f; f.pitch = i < 26 ? 18 : -12;
            if (i == 2) f.keys = JUMP;
            if (i >= 17 && i < 29) f.flags |= ROCKET;
        }).init |= GLIDER;
        new Scenario("wet-launch", 45).expect(p -> p.getY() > 2.1).fill(-2, 1, -2, 2, 1, 2, Blocks.WATER).script((i, f) -> {
            f.pitch = -23; f.yaw = 32;
            if (i == 4) { f.flags = LAUNCH; f.strength = 1.75f; }
            if (i >= 5 && i < 24) f.flags = SPIN;
        });
        new Scenario("riptide", 45).expect(p -> p.getDeltaMovement().z < 0).air(.5, 3, .5).script((i, f) -> {
            if (i == 0) { f.spin = 20; f.impulse(false, 0.28, 0.53, 1.72); }
            if (i < 9) f.flags |= SPIN;
            if (i == 8) f.flags |= HIT;
        });
    }

    static BlockState liquid(Block block, int level) { return block.defaultBlockState().setValue(LiquidBlock.LEVEL, level); }
    /** 26.4 가 다시 짠 것만 모은 판: 물에서 나오기, 얕은 물, 두 유체, 낙하 거리. 26.3 의 정답에는 없다 */
    static void fluids() {
        for (boolean jump : new boolean[]{false, true})
            new Scenario("climb-out-" + jump, 70).air(.5, 2, .5).hold(FORWARD | (jump ? JUMP : 0)).fill(-2, 1, -1, 2, 2, 3, Blocks.WATER)
                .fill(-2, 1, 4, 2, 2, 8, Blocks.STONE).expect(p -> jump ? p.getY() == 3 && p.onGround() : p.horizontalCollision && p.isInWater());
        for (int level : new int[]{3, 5, 7})
            new Scenario("shallow-jump-" + level, 60).hold(FORWARD | JUMP).fill(-2, 1, -1, 2, 1, 12, liquid(Blocks.WATER, level)).expect(Player::isInWater);
        new Scenario("leap", 90).fill(-3, 1, -6, 3, 4, 40, Blocks.WATER).expect(p -> !p.isInWater() && p.getY() > 4.9).script((i, f) -> {
            f.keys = FORWARD | SPRINT;
            f.pitch = i < 14 ? 40 : i < 60 ? -60 : 30;
        });
        new Scenario("plunge", 60).air(.5, 12, .5).fill(-1, 1, -1, 1, 4, 1, Blocks.WATER).expect(Player::isUnderWater);
        for (int deep : new int[]{0, 1})  // 물과 용암에 함께 잠긴다. 둘째 판은 용암이 더 깊다
            new Scenario("two-fluids-" + deep, 60).air(1, 3, .5).expect(p -> p.isInWater() && p.isInLava()).script((i, f) -> f.keys = FORWARD | (i > 25 ? JUMP : 0))
                .fill(-2, 1, -3, 0, 1, 12, liquid(Blocks.WATER, deep * 4)).fill(1, 1, -3, 3, 1, 12, liquid(Blocks.LAVA, 4 - deep * 4));
        var cross = new Scenario("cross-current", 60).air(1, 1.2, 3.5).expect(p -> p.isInWater() && p.isInLava());
        for (int z = 0; z < 7; z++) cross.fill(-2, 1, z, 0, 1, z, liquid(Blocks.WATER, z)).fill(1, 1, z, 3, 1, z, liquid(Blocks.LAVA, 6 - z));
        for (var layer : List.of(Blocks.WATER, Blocks.LAVA, Blocks.LADDER, Blocks.COBWEB, Blocks.SWEET_BERRY_BUSH))
            for (double x : new double[]{.5, 1.2})  // 1.2 에서는 몸만 스치고 발의 가운데는 지나가지 않는다
                new Scenario("fall-" + BuiltInRegistries.BLOCK.getKey(layer).getPath() + "-" + x, 70).air(x, 12, .5).fill(0, 6, 0, 0, 6, 0, layer).expect(p -> p.getY() < 6.95);
        random(0x2640000L, 100, "random-fluid-", Stream.of(Blocks.STONE, Blocks.OAK_SLAB, Blocks.LADDER, Blocks.COBWEB, Blocks.BUBBLE_COLUMN).map(Block::defaultBlockState).toList(),
            List.of(liquid(Blocks.WATER, 0), liquid(Blocks.WATER, 2), liquid(Blocks.WATER, 5), liquid(Blocks.WATER, 8), liquid(Blocks.LAVA, 0), liquid(Blocks.LAVA, 4)));
    }

    static void random(long seed, int count, String prefix, List<BlockState> solid, List<BlockState> more) {
        var rng = new Random(seed);
        Block[] floor = {Blocks.STONE, Blocks.ICE, Blocks.BLUE_ICE, Blocks.SLIME_BLOCK, Blocks.SOUL_SAND, Blocks.HONEY_BLOCK};
        var obstacles = new ArrayList<>(solid);
        obstacles.addAll(more);
        for (int n = 0; n < count; n++) {
            var s = new Scenario(prefix + n, 200);
            s.border = 44;
            if (rng.nextBoolean()) s.init |= AUTO;
            if (rng.nextBoolean()) s.init &= ~DOUBLE;
            if (n % 5 == 0) s.attr(Attributes.MOVEMENT_SPEED, .06 + rng.nextDouble() * .125);
            if (n % 6 == 0) s.attr(Attributes.GRAVITY, .04 + rng.nextDouble() * .09);
            if (n % 7 == 0) s.attr(Attributes.SCALE, .6 + rng.nextDouble() * .8);
            if (n % 8 == 0) s.attr(Attributes.WATER_MOVEMENT_EFFICIENCY, rng.nextDouble());
            if (n % 9 == 0) s.init |= MAY_FLY;
            for (int q = 0; q < 15; q++) {
                int x = rng.nextInt(27) - 13, z = rng.nextInt(27) - 13;
                s.fill(x, 0, z, x + 3, 0, z + 3, floor[rng.nextInt(floor.length)]);
            }
            for (int q = 0; q < 20; q++) {
                int x = rng.nextInt(21) - 10, z = rng.nextInt(21) - 10;
                if (Math.abs(x) < 2 && Math.abs(z) < 2) continue;
                s.fill(x, 1, z, x + rng.nextInt(2), 1 + rng.nextInt(2), z + rng.nextInt(2), obstacles.get(rng.nextInt(obstacles.size())));
            }
            float yaw = rng.nextFloat() * 360 - 180, pitch = 0;
            int held = 0, flags = 0, food = 20, boost = 0;
            for (int t = 0; t < s.frames.length; t++) {
                Frame f = s.frames[t];
                if (t == 0 || rng.nextInt(10) == 0) {
                    held = rng.nextInt(4) == 0 ? rng.nextInt(16) : FORWARD | (rng.nextInt(3) << 2);
                    if (rng.nextBoolean()) held |= SPRINT;
                    if (rng.nextInt(6) == 0) held |= SHIFT;
                    if (rng.nextInt(3) == 0) held |= JUMP;
                    flags = rng.nextInt(7) == 0 ? USING : 0;
                    if (rng.nextInt(9) == 0) flags |= SLOW;
                    food = rng.nextInt(10) == 0 ? 5 : 20;
                    boost = rng.nextInt(9) == 0 ? 1 + rng.nextInt(2) : 0;
                    yaw += rng.nextFloat() * 140 - 70;
                    pitch = rng.nextFloat() * 90 - 45;
                }
                f.keys = held;
                f.flags = flags;
                f.food = food;
                f.jumpBoost = boost;
                if (rng.nextBoolean()) yaw += rng.nextFloat() * 10 - 5;
                f.yaw = yaw; f.pitch = pitch;
                if (rng.nextInt(95) == 0)
                    f.impulse(rng.nextBoolean(), rng.nextDouble() - .5, rng.nextDouble() * .5, rng.nextDouble() - .5);
            }
        }
    }

    public static void main(String[] args) throws Exception {
        long start = System.nanoTime();
        setup();
        scripted();
        random(0x263ea2026L, 200, "random-", Stream.of(Blocks.STONE, Blocks.STONE_SLAB, Blocks.OAK_STAIRS, Blocks.COBWEB, Blocks.SWEET_BERRY_BUSH,
            Blocks.WATER, Blocks.POWDER_SNOW, Blocks.SCAFFOLDING).map(Block::defaultBlockState).toList(), List.of());
        fluids();
        var path = Path.of(args[0]);
        Files.createDirectories(path.toAbsolutePath().getParent());
        int total = 0;
        try (var out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(path)))) {
            out.writeInt(0x50485931);
            out.writeInt(cases.size());
            for (var scenario : cases) {
                try { scenario.run(out); }
                catch (Throwable error) { throw new AssertionError(scenario.name, error); }
                total += scenario.frames.length;
            }
        }
        System.out.printf("이동 정답 %d개 시나리오 %d틱 (%.2f초)%n", cases.size(), total, (System.nanoTime() - start) * 1e-9);
        System.exit(0);
    }
}
