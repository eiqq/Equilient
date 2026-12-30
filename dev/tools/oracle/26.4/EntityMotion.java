// dev/tools/oracle.sh EntityMotion build/entity_motion/ticks.bin
import java.io.*;
import java.lang.reflect.Field;
import java.nio.file.*;
import java.util.*;
import java.util.function.Predicate;
import com.mojang.authlib.GameProfile;
import com.mojang.math.Transformation;
import io.netty.buffer.Unpooled;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.joml.Quaternionf;
import net.minecraft.SharedConstants;
import net.minecraft.client.Minecraft;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.player.*;
import net.minecraft.core.*;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.particles.ParticleOptions;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.network.PacketProcessor;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.game.*;
import net.minecraft.network.syncher.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.sounds.*;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.RandomSource;
import net.minecraft.world.*;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.damagesource.DamageSources;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.ai.attributes.*;
import net.minecraft.world.entity.boss.enderdragon.EndCrystal;
import net.minecraft.world.flag.FeatureFlags;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import net.minecraft.world.level.*;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.border.WorldBorder;
import net.minecraft.world.level.chunk.*;
import net.minecraft.world.level.chunk.status.ChunkStatus;
import net.minecraft.world.level.entity.EntityTickList;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.phys.*;
import net.minecraft.world.phys.shapes.VoxelShape;
import net.minecraft.world.scores.Scoreboard;

@SuppressWarnings({"unchecked","rawtypes"})
public class EntityMotion {
    static <T> T empty(Class<T> t) throws Exception {
        var u = Class.forName("sun.misc.Unsafe");
        var f = u.getDeclaredField("theUnsafe");
        f.setAccessible(true);
        return t.cast(u.getMethod("allocateInstance", Class.class).invoke(f.get(null), t));
    }
    static Field field(Class<?> type, String name) throws Exception {
        for (Class<?> c = type; c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {}
        }
        throw new NoSuchFieldException(name);
    }
    static void set(Object obj, String name, Object v) throws Exception {
        field(obj.getClass(), name).set(obj, v);
    }
    static Minecraft mc;
    static ClientPacketListener wire;
    static World world;
    static RegistryAccess.Frozen registries;
    static DataOutputStream out;
    static StreamCodec play;
    static EntityTickList ticking;
    static int samples, packets, frames;

    // 그리기·소리·청크 저장소만 비우고 패킷 처리와 엔티티 틱은 실제 클라이언트에 맡긴다.
    static class World extends ClientLevel {
        Map<Integer, Entity> entities;
        Map<Long, BlockState> blocks;
        LevelChunk chunk;
        Map<Long,LevelChunk> chunks;
        long time;
        World() { super(null,null,null,null,0,0,null,0); }
        @Override public Entity getEntity(int id) { return entities.get(id); }
        @Override public List<AbstractClientPlayer> players() {
            return entities.values().stream().filter(e -> e instanceof AbstractClientPlayer).map(e -> (AbstractClientPlayer)e).toList();
        }
        @Override public boolean isClientSide() { return true; }
        @Override public int getMinY() { return -64; }
        @Override public int getHeight() { return 384; }
        @Override public long getGameTime() { return time; }
        @Override public boolean isRainingAt(BlockPos pos) { return false; }
        @Override public int getRawBrightness(BlockPos pos,int skyDarken) { return 15-skyDarken; }
        @SuppressWarnings("deprecation")
        @Override public float getLightLevelDependentMagicValue(BlockPos pos) { return 1; }
        @Override public ChunkAccess getChunk(int x, int z, ChunkStatus s, boolean load) { return chunks.getOrDefault(ChunkPos.pack(x,z),chunk); }
        @Override public BlockGetter getChunkForCollisions(int x, int z) { return this; }
        @Override public boolean hasChunk(int x, int z) { return true; }
        @Override public BlockState getBlockState(BlockPos p) { return blocks.getOrDefault(p.asLong(), Blocks.AIR.defaultBlockState()); }
        @Override public FluidState getFluidState(BlockPos p) { return getBlockState(p).getFluidState(); }
        @Override public List<Entity> getEntities(Entity e, AABB b, Predicate<? super Entity> test) {
            return entities.values().stream().filter(x -> x != e && b.intersects(x.getBoundingBox()) && test.test(x)).toList();
        }
        @Override public List<VoxelShape> getEntityCollisions(Entity e, AABB b) { return List.of(); }
        @Override public void addParticle(ParticleOptions p,double x,double y,double z,double a,double b,double c) {}
        @Override public void playLocalSound(double x,double y,double z,SoundEvent s,SoundSource source,float v,float p,boolean delay) {}
        @Override public void playSeededSound(Entity e,double x,double y,double z,Holder<SoundEvent> s,SoundSource source,float v,float p,long seed) {}
        @Override public void playSeededSound(Entity e,Entity other,Holder<SoundEvent> s,SoundSource source,float v,float p,long seed) {}
    }
    static <T> Registry<T> registry(HolderLookup.RegistryLookup<T> domain) {
        var r = new MappedRegistry<T>((net.minecraft.resources.ResourceKey)domain.key(),domain.registryLifecycle());
        domain.listElements().forEach(h -> Registry.register(r,h.key(),h.value()));
        return r.freeze();
    }
    static Entity create(EntityType<?> type) throws Exception {
        if (type == EntityTypes.PLAYER) return new RemotePlayer(world,new GameProfile(new UUID(0,23),"test")) {
            @Override public GameType gameMode() { return GameType.SURVIVAL; }
        };
        return type.create(world,new EntitySpawnRequest(EntitySpawnReason.LOAD,true));
    }
    static void setup() throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var lookup = VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(DataComponentInitializers.PendingComponents::apply);
        var builtins = RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY);
        var packs = ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        try (var resources = new MultiPackResourceManager(PackType.SERVER_DATA,packs.openAllSelected())) {
            TagLoader.loadTagsForExistingRegistries(resources,builtins).forEach(t -> t.apply());
        }
        List<Registry<?>> regs = new ArrayList<>();
        builtins.registries().forEach(r -> regs.add(r.value()));
        for (var r : lookup.listRegistries().toList()) {
            String k = r.key().identifier().getPath();
            if (k.endsWith("variant") || k.endsWith("archetype")) regs.add(registry(r));
        }
        registries = new RegistryAccess.ImmutableRegistryAccess(regs).freeze();
        play = GameProtocols.CLIENTBOUND_TEMPLATE.bind(RegistryFriendlyByteBuf.decorator(registries)).codec();
        Stubs.fill();
        mc = empty(Minecraft.class);
        set(mc,"instance",mc);
        set(mc,"packetProcessor",new PacketProcessor(Thread.currentThread()));
        world = empty(World.class);
        mc.level = world;
        mc.player = empty(LocalPlayer.class);
        set(mc.player,"bb",new AABB(1e6,1e6,1e6,1e6+1,1e6+1,1e6+1));
        wire = empty(ClientPacketListener.class);
        set(wire,"minecraft",mc);
        set(wire,"level",world);
        set(wire,"enabledFeatures",FeatureFlags.VANILLA_SET);
        set(wire,"scoreboard",new Scoreboard());
        set(wire,"removedPlayerVehicleId",OptionalInt.empty());
        set(world,"registryAccess",registries);
        set(world,"minecraft",mc);
        set(world,"connection",wire);
        set(world,"isClientSide",true);
        set(world,"random",RandomSource.create(19));
        set(world,"soundSeedGenerator",world.getRandom());
        set(world,"damageSources",empty(DamageSources.class));
        var data = new ClientLevel.ClientLevelData(Difficulty.NORMAL,false,false);
        set(world,"levelData",data);
        set(world,"clientLevelData",data);
        set(world,"tickRateManager",new TickRateManager());
        set(world,"worldBorder",new WorldBorder());
        set(world,"environmentAttributes",EnvironmentAttributeSystem.builder().build());
        world.entities = new LinkedHashMap<>();
        world.blocks = new HashMap<>();
        world.chunks = new HashMap<>();
        world.chunk = chunk();
        set(world,"tickingEntities",ticking = new EntityTickList());
    }
    static LevelChunk chunk() throws Exception {
        var chunk = empty(LevelChunk.class);
        var sections = new LevelChunkSection[world.getSectionsCount()];
        for (int i=0;i<sections.length;i++)
            sections[i]=new LevelChunkSection(new PalettedContainer<>(Blocks.AIR.defaultBlockState(), Strategy.createForBlockStates(Block.BLOCK_STATE_REGISTRY)),null);
        set(chunk,"levelHeightAccessor",world);
        set(chunk,"sections",sections);
        return chunk;
    }

    static void reset(boolean modern) throws Exception {
        world.entities.clear();
        world.blocks.clear();
        world.chunks.clear();
        world.time = 0;
        world.tickRateManager().setTickRate(20);
        set(world,"tickingEntities",ticking = new EntityTickList());
        set(wire,"enabledFeatures",modern ? FeatureFlags.VANILLA_SET.join(net.minecraft.world.flag.FeatureFlagSet.of(FeatureFlags.MINECART_IMPROVEMENTS)) : FeatureFlags.VANILLA_SET);
        out.writeByte(1);
        out.writeBoolean(modern);
    }
    static void fill(int x0,int y0,int z0,int x1,int y1,int z1,BlockState block) throws Exception {
        for (int x=x0;x<=x1;x++) for (int y=y0;y<=y1;y++) for (int z=z0;z<=z1;z++) {
            world.blocks.put(BlockPos.asLong(x,y,z),block);
            long key=ChunkPos.pack(x>>4,z>>4);
            if (!world.chunks.containsKey(key)) world.chunks.put(key,chunk());
            world.chunks.get(key).getSection(world.getSectionIndex(y)).setBlockState(x&15,y&15,z&15,block);
        }
        out.writeByte(7);
        for (int n : new int[]{x0,y0,z0,x1,y1,z1,Block.getId(block)}) out.writeInt(n);
    }
    static void packet(Packet<?> p) throws Exception {
        var bytes = Unpooled.buffer();
        play.encode(bytes,p);
        out.writeByte(2);
        out.writeInt(bytes.readableBytes());
        bytes.getBytes(0,out,bytes.readableBytes());
        var decoded = (Packet)play.decode(bytes);
        if (bytes.isReadable()) throw new IOException("패킷 뒷부분");
        bytes.release();
        if (decoded instanceof ClientboundAddEntityPacket a) {
            var e = create(a.getType());
            e.recreateFromPacket(a);
            // 서버에서 보내지 않는 회전 시작값만 같은 시드로 맞춘다.
            if (e instanceof EndCrystal crystal) crystal.time = RandomSource.create(0).nextInt(100000);
            world.entities.put(a.getId(),e);
            ticking.add(e);
        } else if (decoded instanceof ClientboundSetTimePacket t) world.time = t.gameTime();
        else decoded.handle(wire);
        packets++;
    }
    static Entity spawn(String name,int id,Vec3 pos,Vec3 speed,int data) throws Exception {
        var type = BuiltInRegistries.ENTITY_TYPE.getValue(net.minecraft.resources.Identifier.withDefaultNamespace(name));
        packet(new ClientboundAddEntityPacket(id,new UUID(123,id),pos.x,pos.y,pos.z,-29,173,type,data,speed,-151));
        return world.getEntity(id);
    }
    static Entity spawn(String name,int id) throws Exception {
        return spawn(name,id,new Vec3(2.125,4.5,-3.375),Vec3.ZERO,0);
    }
    static SynchedEntityData.DataValue<?> datum(Class<?> cls,String key,Object value) throws Exception {
        return SynchedEntityData.DataValue.create((EntityDataAccessor)field(cls,"DATA_"+key).get(null),value);
    }
    static void data(Entity e,Object... pairs) throws Exception {
        List<SynchedEntityData.DataValue<?>> list = new ArrayList<>();
        for (int i=0; i<pairs.length; i+=2) list.add(datum(e.getClass(),(String)pairs[i],pairs[i+1]));
        packet(new ClientboundSetEntityDataPacket(e.getId(),list));
    }
    static void seat(int id,int... ids) throws Exception {
        var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(),registries);
        buf.writeVarInt(id);
        buf.writeVarIntArray(ids);
        packet(ClientboundSetPassengersPacket.STREAM_CODEC.decode(buf));
        buf.release();
    }
    static void vec(Vec3 v) throws IOException { out.writeDouble(v.x); out.writeDouble(v.y); out.writeDouble(v.z); }
    static void sample(Entity e) throws IOException {
        out.writeByte(4);
        out.writeInt(e.getId());
        out.writeInt(e.tickCount);
        vec(e.position()); vec(e.oldPosition()); vec(e.getDeltaMovement());
        vec(e.getPositionCodec().getBase());
        var target=e.getClientPositionAndRotation();
        vec(target.position()); out.writeFloat(target.yRot()); out.writeFloat(target.xRot());
        out.writeFloat(e.getYRot()); out.writeFloat(e.getXRot()); out.writeFloat(e.yRotO); out.writeFloat(e.xRotO);
        out.writeBoolean(e.onGround()); out.writeBoolean(e.isInterpolating());
        out.writeInt(e.isPassenger() ? e.getVehicle().getId() : -1);
        if (e instanceof EndCrystal crystal) out.writeInt(crystal.time);
        out.writeBoolean(e instanceof LivingEntity);
        if (e instanceof LivingEntity l) {
            out.writeFloat(l.yHeadRot); out.writeFloat(l.yHeadRotO);
            out.writeFloat(l.yBodyRot); out.writeFloat(l.yBodyRotO); out.writeFloat(l.getScale());
        }
        samples++;
    }
    static void tick() throws Exception {
        out.writeByte(3);
        world.time++;
        for (var e : world.entities.values()) if (!e.isPassenger() && !e.isRemoved()) world.tickNonPassenger(e);
        for (var e : world.entities.values()) {
            if (e.isRemoved()) { out.writeByte(6); out.writeInt(e.getId()); }
            else sample(e);
        }
        world.entities.values().removeIf(Entity::isRemoved);
    }
    static void draw(Display d,float partial) throws IOException {
        out.writeByte(5);
        out.writeInt(d.getId());
        out.writeFloat(partial);
        var state = d.renderState();
        out.writeBoolean(state!=null);
        if (state==null) return;
        vec(d.getPosition(partial)); out.writeFloat(d.getYRot(partial)); out.writeFloat(d.getXRot(partial));
        float t = d.calculateInterpolationProgress(partial);
        out.writeFloat(t);
        for (float f : state.transformation().get(t).getMatrix().get(new float[16])) out.writeFloat(f);
        out.writeFloat(state.shadowRadius().get(t)); out.writeFloat(state.shadowStrength().get(t));
        out.writeInt(state.brightnessOverride()); out.writeInt(state.billboardConstraints().ordinal());
        out.writeInt(state.glowColorOverride());
        out.writeBoolean(d instanceof Display.TextDisplay);
        if (d instanceof Display.TextDisplay text) {
            var s = text.textRenderState();
            out.writeInt(s.textOpacity().get(t)); out.writeInt(s.backgroundColor().get(t));
            out.writeInt(s.lineWidth()); out.writeInt(s.flags());
            out.writeUTF(s.text().getString());
        } else if (d instanceof Display.ItemDisplay item) {
            var s = item.itemRenderState();
            out.writeUTF(s.itemStack().isEmpty() ? "" : BuiltInRegistries.ITEM.getKey(s.itemStack().getItem()).toString());
            out.writeInt(s.itemStack().getCount()); out.writeInt(s.itemTransform().getId());
        } else if (d instanceof Display.BlockDisplay block) {
            out.writeInt(Block.getId(block.blockRenderState().blockState()));
        }
        frames++;
    }
    static void transformation(Entity e,Transformation t) throws Exception {
        data(e,"TRANSLATION_ID",new Vector3f(t.translation()),"LEFT_ROTATION_ID",new Quaternionf(t.leftRotation()),
               "SCALE_ID",new Vector3f(t.scale()),"RIGHT_ROTATION_ID",new Quaternionf(t.rightRotation()));
    }
    static void projectileTests() throws Exception {
        for (String type : List.of("arrow","spectral_arrow","trident","egg","ender_pearl","snowball","experience_bottle",
                "splash_potion","lingering_potion","small_fireball","fireball","dragon_fireball","wither_skull","wind_charge",
                "breeze_wind_charge","llama_spit","shulker_bullet","eye_of_ender","firework_rocket","fishing_bobber","ice_ball")) {
            reset(false);
            boolean hook = type.equals("fishing_bobber");
            if (hook) spawn("player",11);
            var e = spawn(type,12,new Vec3(3.125,19.75,1.25),new Vec3(.341,.139,-.86),hook ? 11 : 0);
            for (int i=0;i<42;i++) {
                if (i==6 && type.equals("wither_skull")) data(e,"DANGEROUS",true);
                if (i==7 && e instanceof net.minecraft.world.entity.projectile.hurtingprojectile.AbstractHurtingProjectile)
                    packet(new ClientboundProjectilePowerPacket(12,.037));
                if (i==9 || i==22) data(e,"NO_GRAVITY",i==9);
                if (i==10 && type.equals("firework_rocket")) data(e,"SHOT_AT_ANGLE",true);
                if (i==11 || i==25) packet(new ClientboundSetEntityMotionPacket(12,i==11 ? new Vec3(-.72,-.49,.31) : Vec3.ZERO));
                if (i==15) packet(new ClientboundMoveEntityPacket.PosRot(12,new VecDelta.Linear((short)325,(short)-149,(short)63),(byte)-56,(byte)39,false));
                if (i==27) packet(new ClientboundSetEntityMotionPacket(12,new Vec3(.051,-.34,-.075)));
                if (i==34 && hook) data(e,"HOOKED_ENTITY",12);
                tick();
            }
        }
        // 벽에 박힌 화살에 다시 속도를 주고 충성 삼지창은 주인에게 돌아오게 둔다.
        for (String type : List.of("arrow","trident","snowball","small_fireball","firework_rocket","fishing_bobber","ice_ball")) {
            reset(false);
            fill(5,0,-2,5,6,2,Blocks.STONE.defaultBlockState());
            fill(-2,0,-2,6,0,2,Blocks.STONE_SLAB.defaultBlockState());
            boolean returning = type.equals("trident"), owned = returning || type.equals("fishing_bobber");
            if (owned) spawn("player",11);
            var e = spawn(type,12,new Vec3(.3,2.9,.2),new Vec3(1.64,-.15,-.017),owned ? 11 : 0);
            if (returning) {
                var key = (EntityDataAccessor<Byte>)field(e.getClass(),"ID_LOYALTY").get(null);
                packet(new ClientboundSetEntityDataPacket(12,List.of(SynchedEntityData.DataValue.create(key,(byte)3))));
            }
            for (int i=0;i<33;i++) {
                if (i==7 && !returning) packet(new ClientboundSetEntityMotionPacket(12,new Vec3(-.21,-.68,.04)));
                tick();
            }
        }
        for (String type : List.of("arrow","trident","snowball","fireball","fishing_bobber","llama_spit","ice_ball")) {
            reset(false);
            fill(-4,-5,-4,4,0,4,Blocks.WATER.defaultBlockState());
            boolean hook = type.equals("fishing_bobber");
            if (hook) spawn("player",11);
            var e = spawn(type,12,new Vec3(.5,.81,.5),new Vec3(-.075,0,.082),hook ? 11 : 0);
            if (hook) packet(new ClientboundSetTimePacket(12345L,Map.of()));
            e.getRandom().setSeed(0);
            for (int i=0;i<14;i++) {
                if (i==7 && hook) data(e,"BITING",true);
                tick();
            }
        }
        // 유속의 효과만 따로 보려고 스스로 가속하지 않는 엔더의 눈을 쓴다.
        for (Block liquid : List.of(Blocks.WATER,Blocks.LAVA)) {
            reset(false);
            for (int x=0;x<6;x++) fill(x,0,-1,x,0,1,
                liquid.defaultBlockState().setValue(net.minecraft.world.level.block.LiquidBlock.LEVEL,x));
            spawn("eye_of_ender",12,new Vec3(.55,.32,.5),Vec3.ZERO,0);
            for (int i=0;i<26;i++) tick();
        }
        reset(false);
        fill(0,0,0,0,4,0,Blocks.BUBBLE_COLUMN.defaultBlockState().setValue(net.minecraft.world.level.block.BubbleColumnBlock.DRAG_DOWN,false));
        spawn("snowball",12,new Vec3(.5,.1,.5),Vec3.ZERO,0);
        for (int i=0;i<23;i++) tick();
        reset(false);
        var target = spawn("player",11);
        spawn("fireball",12,new Vec3(-1,5,-3.3),new Vec3(.7,0,0),0);
        var rocket = spawn("firework_rocket",13);
        data(rocket,"ATTACHED_TO_TARGET",OptionalInt.of(11));
        for (int i=0;i<12;i++) {
            if (i==4) data(target,"SHARED_FLAGS_ID",(byte)128);
            tick();
        }
    }
    static void displays() throws Exception {
        reset(false);
        for (String type : List.of("item_display","text_display","block_display")) {
            var e = spawn(type,1+world.entities.size());
            draw((Display)e,0);
            data(e,"TRANSFORMATION_INTERPOLATION_DURATION_ID",9,"POS_ROT_INTERPOLATION_DURATION_ID",4);
            if (e instanceof Display.TextDisplay) data(e,"TEXT_OPACITY_ID",(byte)244,"BACKGROUND_COLOR_ID",0x654a12ed);
            if (e instanceof Display.ItemDisplay) data(e,"ITEM_STACK_ID",new ItemStack(Items.DIAMOND));
            if (e instanceof Display.BlockDisplay) data(e,"BLOCK_STATE_ID",Blocks.DIAMOND_BLOCK.defaultBlockState());
        }
        var a = new Transformation(new Vector3f(-1.3f,2.7f,8.1f),new Quaternionf().rotationYXZ(.51f,-.43f,1.1f),
                      new Vector3f(.3f,1.9f,2.6f),new Quaternionf().rotationXYZ(.85f,1.21f,-.23f));
        var b = new Transformation(new Matrix4f().translate(4,1.2f,-2).rotateXYZ(1.7f,-.2f,2.4f).scale(2.1f,.4f,-1.5f).rotateY(.8f));
        for (int i=0;i<47;i++) {
            for (var e : world.entities.values()) {
                int id = e.getId();
                if (i==4 || i==5 || i==14 || i==34) {
                    if (e instanceof Display.TextDisplay) data(e,"LINE_WIDTH_ID",100+i,"STYLE_FLAGS_ID",(byte)(i&31),
                        "TEXT_ID",net.minecraft.network.chat.Component.literal("show "+i));
                    if (e instanceof Display.ItemDisplay) data(e,"ITEM_DISPLAY_ID",(byte)(i%10),"ITEM_STACK_ID",new ItemStack(Items.APPLE,i));
                    if (e instanceof Display.BlockDisplay) data(e,"BLOCK_STATE_ID",Blocks.REDSTONE_BLOCK.defaultBlockState());
                    draw((Display)e,.375f);
                }
                if (i==2 || i==19) data(e,"GLOW_COLOR_OVERRIDE_ID",0xff123456+i,"VIEW_RANGE_ID",3.5f);
                if (i==1 || i==5 || i==8 || i==12 || i==18 || i==21 || i==25 || i==31) {
                    data(e,"TRANSFORMATION_INTERPOLATION_START_DELTA_TICKS_ID",i==8 ? -2 : i==1 ? 2 : 0);
                    transformation(e,i==1 || i==12 || i==21 ? a : b);
                    data(e,"SHADOW_RADIUS_ID",i*.031f,"SHADOW_STRENGTH_ID",.94f-i*.021f,"BRIGHTNESS_OVERRIDE_ID",i==5 ? -1 : 0x9000d0,
                             "BILLBOARD_RENDER_CONSTRAINTS_ID",(byte)(i%4));
                    if (e instanceof Display.TextDisplay)
                        data(e,"TEXT_OPACITY_ID",(byte)(i*51),"BACKGROUND_COLOR_ID",0xab133f29*i);
                }
                if (i==6 || i==7) transformation(e,b);
                if (i==10) data(e,"TRANSFORMATION_INTERPOLATION_START_DELTA_TICKS_ID",0);
                if (i==14) data(e,"TRANSFORMATION_INTERPOLATION_DURATION_ID",3);
                if (i==18 || i==21) data(e,"TRANSFORMATION_INTERPOLATION_DURATION_ID",i==18 ? 0 : 11);
                if (i==26) data(e,"POS_ROT_INTERPOLATION_DURATION_ID",0);
                if (i==30) data(e,"BILLBOARD_RENDER_CONSTRAINTS_ID",(byte)-1);
                if (i%3==0) packet(new ClientboundMoveEntityPacket.PosRot(id,new VecDelta.Linear((short)751,(short)-377,(short)99),(byte)(-122+i),(byte)(82-i),false));
            }
            tick();
            if (i!=7 && i!=11) for (var e : world.entities.values())
                for (float t : new float[]{0,.001f,.0625f,.125f,.222222f,.375f,.5f,.814f,.985f,1,.73f}) draw((Display)e,t);
        }
    }
    static void continuousDisplay() throws Exception {
        reset(false);
        var list = List.of((Display)spawn("block_display",1),(Display)spawn("item_display",2),(Display)spawn("text_display",3));
        // 매 틱 재시작하는 공연. 같은 회전의 두 부호와 0에 가까운 배율도 섞는다.
        for (int i=0;i<96;i++) {
            float a=i*.37f;
            var left = new Quaternionf().rotationXYZ(a,a*-.7f,a*.11f);
            if ((i&1)!=0) left.mul(-1f);
            var pose = new Transformation(new Vector3f(a-10,1.125f-a,a*.3f),left,
                new Vector3f((i%7-3)*.002f,1+a*.05f,1.25f),new Quaternionf().rotationZ(i*.0003f));
            if (i%4==3) pose = new Transformation(new Matrix4f(pose.getMatrix()).m10(.32f));
            for (var e : list) {
                data(e,"TRANSFORMATION_INTERPOLATION_START_DELTA_TICKS_ID",i%19==0 ? 1 : 0,
                       "TRANSFORMATION_INTERPOLATION_DURATION_ID",i%13==0 ? 0 : 1+i%6);
                transformation(e,pose);
                if (e instanceof Display.TextDisplay) data(e,"TEXT_OPACITY_ID",(byte)(i*17),"BACKGROUND_COLOR_ID",0x518c8301*i);
                if (i%5==0) draw(e,.9f);
            }
            tick();
            for (var e : list) for (float t : new float[]{0,.023f,.41f,.866f,1}) draw(e,t);
        }
    }
    static void flags(String type) throws Exception {
        reset(false);
        var e=spawn(type,81);
        if (e instanceof Display) data(e,"POS_ROT_INTERPOLATION_DURATION_ID",3);
        for (int mask=0;mask<512;mask++) {
            Vec3 pos=new Vec3((mask%3-1)*.325,(mask%5-2)*.25,.125);
            if (mask%7==0) pos = new Vec3(64,0,0);
            if (mask%13==0) pos = new Vec3(64.00001,0,0);
            var change=new PositionMoveRotation(pos,new Vec3(.03125,-.01,.00625),mask%2==0 ? -28.51f : 31.1f,mask%3==0 ? 22.8f : -14.8f);
            packet(new ClientboundTeleportEntityPacket(81,change,Relative.unpack(mask),(mask&2)!=0));
            sample(e);
            tick();
            if (mask%17==0) {
                packet(new ClientboundMoveEntityPacket.Pos(81,new VecDelta.Linear((short)37,(short)47,(short)0),false));
                sample(e);
            }
        }
    }
    static void interpolation(String type,boolean changeRate) throws Exception {
        reset(false);
        var e = spawn(type,19);
        if (e instanceof Display) data(e,"POS_ROT_INTERPOLATION_DURATION_ID",4);
        var steps = List.of(new VecDelta.Stepped.DeltaStep((short)325,(short)-141,(short)399,2),
            new VecDelta.Stepped.DeltaStep((short)501,(short)121,(short)-140,1));
        for (int i=0;i<65;i++) {
            if (changeRate && (i==2 || i==14)) packet(new ClientboundTickingStatePacket(i==2 ? 37 : 12,false));
            if (i==0 || i==1 || i==5) packet(new ClientboundMoveEntityPacket.PosRot(19,new VecDelta.Stepped(steps,i==5),(byte)-121,(byte)37,true));  // startImmediately 두 가지 모두
            if (i==2 || i==14) packet(new ClientboundMoveEntityPacket.Pos(19,new VecDelta.Linear((short)-13,(short)0,(short)33),false));
            if (i==4 || i==16 || i==17) packet(new ClientboundMoveEntityPacket.Rot(19,(byte)(110-i),(byte)-28,true));
            if (i%8==3) packet(new ClientboundRotateHeadPacket(e,(byte)(-100+i*21)));
            if (i==7) packet(new ClientboundEntityPositionSyncPacket(19,PositionPath.stepped(List.of(
                new PositionStep(new Vec3(3,4,5),3),new PositionStep(new Vec3(2,3,4),2)),changeRate),56.8f,-41f,23.5f,false));
            if (i==8) packet(new ClientboundSetEntityMotionPacket(19,new Vec3(.23,-.41,.82)));
            if (i==9 || i==10 || i==18 || i==32 || i==41)
                packet(new ClientboundTeleportEntityPacket(19,new PositionMoveRotation(new Vec3(i==18 ? 70 : 1.25,1,2),
                    new Vec3(.13,.26,-.39),32.1f,77.3f),i==41 ? Set.of() : Relative.ALL,false));
            if (i==24 || i==25 || i==37) packet(new ClientboundEntityPositionSyncPacket(19,PositionPath.of(new Vec3(i==25 ? -120 : 4,5,6)),415,-51,i*9-300,true));
            sample(e);
            tick();
        }
    }
    static void riding(String type) throws Exception {
        reset(false);
        var v = spawn(type,41);
        var r = spawn("armor_stand",42);
        var d = spawn("block_display",43);
        seat(41,42,43);
        for (int i=0;i<18;i++) {
            if (i==1 || i==9) packet(new ClientboundMoveEntityPacket.Rot(41,(byte)-82,(byte)14,false));
            if (i==3 || i==8) for (Entity e : List.of(v,r)) if (e instanceof LivingEntity l) {
                var scale = new AttributeInstance(Attributes.SCALE, x -> {});
                scale.setBaseValue(e==v ? 1.75 : .55);
                if (i==8) scale.setBaseValue(.92);
                packet(new ClientboundUpdateAttributesPacket(e.getId(),List.of(scale)));
            }
            if (i==7) seat(42,43);
            if (i==13) seat(41,43,42);
            if (i==16) seat(41);
            tick();
        }
    }
    static class VehicleTests {
        static void defaults() throws Exception {
            var table = new StringBuilder("constexpr MountDefaults mounts[] = {\n");
            for (var holder : BuiltInRegistries.ENTITY_TYPE.getTagOrEmpty(net.minecraft.tags.EntityTypeTags.CAN_EQUIP_SADDLE)) {
                var type = holder.value();
                var e = create(type);
                if (!(e instanceof LivingEntity m) || !(e instanceof PlayerRideableJumping || e instanceof ItemSteerable)) continue;
                table.append("    {\"").append(BuiltInRegistries.ENTITY_TYPE.getKey(type)).append("\", ")
                     .append(m.getAttributeValue(Attributes.MOVEMENT_SPEED)).append(", ")
                     .append(m.getAttributeValue(Attributes.JUMP_STRENGTH)).append(", ")
                     .append(m.getAttributeValue(Attributes.STEP_HEIGHT)).append(", ")
                     .append(e.is(net.minecraft.tags.EntityTypeTags.CAN_FLOAT_WHILE_RIDDEN)).append("},\n");
            }
            var ghast = (LivingEntity)create(EntityTypes.HAPPY_GHAST);
            table.append("};\nconstexpr double ghastSpeed = ").append(ghast.getAttributeValue(Attributes.FLYING_SPEED))
                 .append(", ghastStep = ").append(ghast.getAttributeValue(Attributes.STEP_HEIGHT)).append(";\n");
            Files.writeString(Path.of("build/entity_motion/mounts.cpp"),table);
        }
        static class Quiet extends net.minecraft.client.sounds.SoundManager {
            Quiet() { super(null); }
            @Override public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance s) {
                return net.minecraft.client.sounds.SoundEngine.PlayResult.NOT_STARTED;
            }
        }
        static class LocalPackets extends net.minecraft.network.Connection {
            LocalPackets() { super(null); }
            @Override public void send(Packet<?> packet) { wire.send(packet); }
        }
        static class Capture extends ClientPacketListener {
            Capture() { super(null,null,null); }
            @Override public boolean hasClientLoaded() { return true; }
            @Override public GameProfile getLocalGameProfile() { return new GameProfile(new UUID(123,32),"driver"); }
            @Override public void send(Packet<?> p) {
                if (!(p instanceof ServerboundMoveVehiclePacket || p instanceof ServerboundPaddleBoatPacket ||
                      p instanceof ServerboundPlayerCommandPacket)) return;
                var bytes = Unpooled.buffer();
                try {
                    outgoing.encode(bytes,p);
                    out.writeByte(9);
                    out.writeInt(bytes.readableBytes());
                    bytes.getBytes(0,out,bytes.readableBytes());
                } catch (IOException ex) { throw new UncheckedIOException(ex); }
                finally { bytes.release(); }
            }
        }
        static class Driver extends LocalPlayer {
            Driver(Minecraft minecraft,World level,Capture session) throws Exception {
                super(minecraft,level,session,null,null,net.minecraft.world.entity.player.Input.EMPTY,false,null,null);
                set(this,"ambientSoundHandlers",List.of());
                input = new KeyboardInput(minecraft.options);
            }
            @Override protected boolean isControlledCamera() { return true; }
            @Override public GameType gameMode() { return GameType.SURVIVAL; }
        }
        static StreamCodec outgoing;
        static final net.minecraft.client.KeyMapping[] keys = new net.minecraft.client.KeyMapping[7];
        static void input(int mask) throws Exception {
            out.writeByte(8);
            out.writeInt(32);
            out.writeByte(mask);
            for (int i=0;i<keys.length;i++) keys[i].setDown((mask & (1<<i))!=0);
        }
        static void local(String type,Capture capture) throws Exception { local(type,capture,null,0); }
        // floor: 바닥에 깔 블록, layout: 0 한 층, 1 줄무늬, 2 드문 기둥, 3 바둑판으로 판 웅덩이
        static void terrain(BlockState floor,int layout) throws Exception {
            fill(-20,-1,-25,20,layout==1||layout==3?1:0,20,Blocks.STONE.defaultBlockState());
            if (layout==0) fill(-20,1,-25,20,1,20,floor);
            if (layout==1) for (int x=-20;x<=20;x+=2) fill(x,1,-25,x,1,20,floor);
            if (layout==2) for (int x=-20;x<=20;x+=3) for (int z=-25;z<=20;z+=3) fill(x,1,z,x,3,z,floor);
            if (layout==3) for (int x=-20;x<=16;x+=4) for (int z=-25+(x/4&1)*4;z<=16;z+=8) fill(x,0,z,x+3,1,z+3,floor);
        }
        static void local(String type,Capture capture,BlockState floor,int layout) throws Exception {
            reset(false);
            boolean raft = type.endsWith("raft"), boat = type.endsWith("boat") || raft;
            boolean nautilus = type.endsWith("nautilus"), camel = type.startsWith("camel");
            boolean pig = type.equals("pig"), strider = type.equals("strider"), ghast = type.equals("happy_ghast");
            if (floor!=null) terrain(floor,layout);
            else fill(-20,-1,-25,20,0,15,Blocks.STONE.defaultBlockState());
            if (floor!=null) {}
            else if (raft) fill(-15,0,-23,15,0,15,Blocks.ICE.defaultBlockState());
            else if (boat || nautilus) fill(-20,1,-25,20,nautilus?9:2,15,Blocks.WATER.defaultBlockState());
            else if (strider) fill(-20,1,-25,20,1,15,Blocks.LAVA.defaultBlockState());
            var vehicle = spawn(type,31,new Vec3(0.5,floor!=null ? 4.3 : boat || strider ? 3.5:1.0,0.5),Vec3.ZERO,0);
            if (nautilus) data(vehicle,"FLAGS_ID",(byte)4);
            if (!boat) packet(new ClientboundSetEquipmentPacket(31,List.of(com.mojang.datafixers.util.Pair.of(
                    ghast ? EquipmentSlot.BODY : EquipmentSlot.SADDLE, new ItemStack(ghast ? Items.HARNESS.asList().getFirst() : Items.SADDLE)))));
            var old = spawn("player",32);
            var p = new Driver(mc,world,capture);
            p.setId(32);
            p.absSnapTo(old.getX(),old.getY(),old.getZ(),old.getYRot(),old.getXRot());
            world.entities.put(32,p);
            ticking.remove(old);
            ticking.add(p);
            input(0);
            // 승차 안내 화면은 생략하고 실제 조작과 이동 보고를 비교한다.
            seat(31,32);
            var previous = mc.player;
            mc.player = p;
            if (pig || strider) {
                if (vehicle.isLocalInstanceAuthoritative()) throw new AssertionError(type);
                packet(new ClientboundSetEquipmentPacket(32,List.of(com.mojang.datafixers.util.Pair.of(
                        pig ? EquipmentSlot.MAINHAND : EquipmentSlot.OFFHAND,
                        new ItemStack(pig ? Items.CARROT_ON_A_STICK : Items.WARPED_FUNGUS_ON_A_STICK)))));
                // 모델 해석기 없이 이미 손에 든 상태로 출발한다.
                set(p.firstPersonHandsAndItems(),"mainHandItem",p.getMainHandItem());
                set(p.firstPersonHandsAndItems(),"offHandItem",p.getOffhandItem());
            }
            if (boat) {
                p.yRotO = vehicle.getYRot();
                p.setYRot(vehicle.getYRot());
                p.setYHeadRot(vehicle.getYRot());
            }
            if (!vehicle.isLocalInstanceAuthoritative()) throw new AssertionError(type);
            for (int i=camel?-53:0;i<(floor==null?52:90);i++) {
                int mask = (i<0 ? 0 : i<33 ? 1 : i<42 ? 2 : 0) | (i>=13 && i<22 ? 4 : i>=27 && i<33 ? 8 : 0);
                if (i>=52) mask = i<82 ? 1 : 0;
                if (!boat && (i>=3 && i<14 || i>=31 && i<36)) mask |= 16;
                if (type.equals("camel_husk") && i==2) mask |= 64;  // 키를 놓아도 앞으로 가는 동안 달린다
                input(mask);
                if (i==11) packet(new ClientboundMoveEntityPacket.Rot(31,(byte)-80,(byte)22,true));
                if (boat && (i==2 || i==28)) data(vehicle,"ID_BUBBLE_TIME",i==2?60:0);
                if (strider && i==2) packet(new ClientboundUpdateAttributesPacket(31,List.of(
                        ((LivingEntity)vehicle).getAttribute(Attributes.MOVEMENT_SPEED))));
                if ((pig || strider) && i==15) data(vehicle,"BOOST_TIME",197);
                if (ghast && (i==20 || i==25)) {
                    var still = (EntityDataAccessor<Boolean>)field(vehicle.getClass(),"STAYS_STILL").get(null);
                    packet(new ClientboundSetEntityDataPacket(31,List.of(SynchedEntityData.DataValue.create(still,i==20))));
                }
                if ((boat || pig || strider || ghast) && i==40) packet(new ClientboundMoveVehiclePacket(PositionAndRotation.of(new Vec3(1.2,3.1,-1.3),18.9f,0)));
                if ((pig || strider) && i==48) {
                    packet(new ClientboundSetEquipmentPacket(32,List.of(com.mojang.datafixers.util.Pair.of(
                            pig ? EquipmentSlot.MAINHAND : EquipmentSlot.OFFHAND,ItemStack.EMPTY))));
                    set(p.firstPersonHandsAndItems(),pig ? "mainHandItem" : "offHandItem",ItemStack.EMPTY);
                }
                out.writeByte(3);
                world.time++;
                world.tickNonPassenger(vehicle);
                p.sendChanges();
                sample(vehicle);
                if (vehicle instanceof net.minecraft.world.entity.vehicle.boat.AbstractBoat b) {
                    for (float t : new float[]{0,.5f,.8f,1}) {
                        out.writeByte(11); out.writeInt(31); out.writeFloat(t);
                        out.writeFloat(b.getRowingTime(0,t)); out.writeFloat(b.getRowingTime(1,t)); out.writeFloat(b.getBubbleAngle(t));
                    }
                }
            }
            mc.player = previous;
        }
        static void cart(boolean modern) throws Exception {
            reset(modern);
            var cart = (net.minecraft.world.entity.vehicle.minecart.AbstractMinecart)spawn("minecart",31);
            if ((cart.getBehavior() instanceof net.minecraft.world.entity.vehicle.minecart.NewMinecartBehavior)!=modern) throw new AssertionError("minecart");
            for (int i=0;i<40;i++) {
                if (i%5==0 || i==1 || i==7) {
                    var from = new Vec3(i*.7,1.1+i*.25,-.125*i);
                    var delta = new Vec3(.22*i,.1+i*.09,.4);
                    if (modern) {
                        var steps = new ArrayList<net.minecraft.world.entity.vehicle.minecart.NewMinecartBehavior.MinecartStep>();
                        for (int j=0;j<4;j++) steps.add(new net.minecraft.world.entity.vehicle.minecart.NewMinecartBehavior.MinecartStep(
                            from.add(delta.scale(j)),delta.scale(1.0/(j+1)),(i*63+j*27)%360,j*18-40,i==15 || j==1 ? 0 : .57f*j+.12f));
                        packet(new ClientboundMoveMinecartPacket(31,steps));
                    } else {
                        packet(new ClientboundSetEntityMotionPacket(31,delta));
                        packet(new ClientboundEntityPositionSyncPacket(31,PositionPath.of(from),i*37,16-i,0,false));
                    }
                }
                tick();
                if (cart.getBehavior() instanceof net.minecraft.world.entity.vehicle.minecart.NewMinecartBehavior b && b.cartHasPosRotLerp()) {
                    for (float t : new float[]{0,.125f,.325f,.75f,.98f,1}) {
                        out.writeByte(10); out.writeInt(31); out.writeFloat(t);
                        vec(b.getCartLerpPosition(t)); vec(b.getCartLerpMovements(t));
                        out.writeFloat(b.getCartLerpYRot(t)); out.writeFloat(b.getCartLerpXRot(t));
                    }
                }
            }
        }
        static boolean surfaces;  // 내가 모는 탈것과 블록 효과 (steer.bin)
        static void steer(Capture capture) throws Exception {
            var layouts = new LinkedHashMap<Block,int[]>();
            layouts.put(Blocks.SLIME_BLOCK,new int[]{0,1});
            layouts.put(Blocks.HONEY_BLOCK,new int[]{0,1,2});
            layouts.put(Blocks.SOUL_SAND,new int[]{1});
            layouts.put(Blocks.ICE,new int[]{1});
            for (var b : List.of(Blocks.COBWEB,Blocks.SWEET_BERRY_BUSH,Blocks.POWDER_SNOW,Blocks.BUBBLE_COLUMN,Blocks.OAK_FENCE,Blocks.COBBLESTONE_WALL,Blocks.OAK_FENCE_GATE))
                layouts.put(b,new int[]{2});
            layouts.put(Blocks.WATER,new int[]{3});
            layouts.put(Blocks.LAVA,new int[]{3});
            for (String type : List.of("oak_boat","bamboo_raft","horse","skeleton_horse","camel","pig","strider","nautilus","happy_ghast"))
                // 2.5칸 넘게 떨어진 말은 가루눈을 딛는다. C++ 은 탈것이 떨어진 거리를 세지 않아서 뺀다
                for (var entry : layouts.entrySet()) if (!type.equals("horse") || entry.getKey()!=Blocks.POWDER_SNOW) for (int layout : entry.getValue()) local(type,capture,entry.getKey().defaultBlockState(),layout);
        }
        static void run() throws Exception {
            if (!surfaces) {
                cart(false);
                cart(true);
            }
            outgoing = GameProtocols.SERVERBOUND_TEMPLATE.bind(RegistryFriendlyByteBuf.decorator(registries),new GameProtocols.Context() {
                public boolean hasInfiniteMaterials() { return false; }
                public boolean canUseCommandBlocks() { return false; }
            }).codec();
            var original = wire;
            var capture = empty(Capture.class);
            set(capture,"minecraft",mc);
            set(capture,"connection",empty(LocalPackets.class));
            set(capture,"level",world);
            set(capture,"scoreboard",new Scoreboard());
            set(capture,"removedPlayerVehicleId",OptionalInt.empty());
            wire = capture;
            set(world,"connection",capture);
            set(mc,"options",empty(net.minecraft.client.Options.class));
            set(mc,"gui",empty(net.minecraft.client.gui.Gui.class));
            set(mc,"tutorial",new net.minecraft.client.tutorial.Tutorial(mc,mc.options));
            set(mc,"soundManager",empty(Quiet.class));
            String[] names = {"keyUp","keyDown","keyLeft","keyRight","keyJump","keyShift","keySprint"};
            for (int i=0;i<names.length;i++) set(mc.options,names[i],keys[i]=empty(net.minecraft.client.KeyMapping.class));
            for (String name : List.of("sprintWindow","autoJump")) {
                var option = empty(net.minecraft.client.OptionInstance.class);
                set(option,"value",name.equals("sprintWindow") ? (Object)7 : false);
                set(mc.options,name,option);
            }
            mc.gameMode = new MultiPlayerGameMode(mc,capture);
            if (surfaces) steer(capture);
            else for (String type : List.of("oak_boat","horse","bamboo_raft","camel","camel_husk","nautilus","pig","strider","happy_ghast")) local(type,capture);
            wire = original;
            set(world,"connection",wire);
        }
    }
    static void freeMotion() throws Exception {
        for (String name : List.of("item","experience_orb","falling_block","tnt","end_crystal","pig","player")) {
            for (int scene=0;scene<4;scene++) {
                reset(false);
                if (scene!=0) fill(-12,-1,-12,14,0,12,scene==2 ? Blocks.ICE.defaultBlockState() : Blocks.STONE.defaultBlockState());
                if (scene==2) fill(5,1,-12,5,5,12,Blocks.STONE.defaultBlockState());
                if (scene==3) fill(-8,1,-8,8,3,8,Blocks.WATER.defaultBlockState());
                var e = spawn(name,11,new Vec3(0.375,4.75,-0.125),new Vec3(.274,.125,-.082),name.equals("falling_block") ? Block.getId(Blocks.SAND.defaultBlockState()) : 0);
                if (name.equals("item")) data(e,"ITEM",new ItemStack(Items.STONE,3));
                if (scene==2 && name.equals("experience_orb")) spawn("player",12,new Vec3(5.25,1,-3),Vec3.ZERO,0);
                for (int i=0;i<72;i++) {
                    if (i==13 && scene==0) data(e,"NO_GRAVITY",true);
                    if (i==22 && scene==0) packet(new ClientboundSetEntityMotionPacket(11,new Vec3(.32,-.11,.0029)));
                    if (i==30 && scene==0) data(e,"NO_GRAVITY",false);
                    tick();
                }
            }
        }
    }
    // 26.4 는 벽에 거는 것이 나타날 때 이전 자리도 함께 맞춘다 (HangingEntity.recreateFromPacket)
    static void hanging() throws Exception {
        for (String type : List.of("painting","item_frame","glow_item_frame","leash_knot")) for (int side=2;side<6;side++) {
            reset(false);
            var e=spawn(type,12,new Vec3(3,19,-5),Vec3.ZERO,side);
            // 처음 그림은 등록부의 첫 항목인데 여기서는 그 차례가 실행할 때마다 다르다. 짝수와 홀수 크기를 정해서 준다
            if (type.equals("painting")) data(e,"PAINTING_VARIANT_ID",Holder.direct(new net.minecraft.world.entity.decoration.painting.PaintingVariant(
                side-1,6-side,net.minecraft.resources.Identifier.withDefaultNamespace("kebab"),Optional.empty(),Optional.empty())));
            sample(e);
            for (int i=0;i<3;i++) tick();
        }
    }
    static void floors() throws Exception {
        for (String type : List.of("item","tnt","falling_block","experience_orb")) {
            for (var floor : List.of(Blocks.STONE_SLAB,Blocks.SLIME_BLOCK,Blocks.HONEY_BLOCK,Blocks.COBWEB,Blocks.BUBBLE_COLUMN,Blocks.LAVA)) {
                reset(false);
                fill(-6,-1,-6,6,0,6,Blocks.STONE.defaultBlockState());
                fill(-6,1,-6,6,1,6,floor.defaultBlockState());
                var e=spawn(type,18,new Vec3(.5,3.125,.5),new Vec3(.025,-.07,-.015),type.equals("falling_block") ? Block.getId(Blocks.SAND.defaultBlockState()) : 0);
                if (type.equals("item")) data(e,"ITEM",new ItemStack(Items.APPLE));
                if (type.equals("tnt")) data(e,"FUSE_ID",28);
                e.getRandom().setSeed(0);
                for (int i=0;i<36;i++) tick();
            }
        }
    }
    interface Test { void run() throws Exception; }
    static int failures;
    static void test(Test t) {
        try { t.run(); }
        catch (Exception | AssertionError ex) { failures++; ex.printStackTrace(); }
    }
    static void tests() {
        test(EntityMotion::displays);
        test(EntityMotion::continuousDisplay);
        for (String type : List.of("end_crystal","block_display","pig","armor_stand","oak_boat","shulker","player","experience_orb")) test(() -> interpolation(type,false));
        test(() -> interpolation("pig",true));
        for (String type : List.of("end_crystal","block_display","pig")) test(() -> flags(type));
        for (String type : List.of("pig","horse","oak_boat","minecart","armor_stand")) test(() -> riding(type));
        test(RiderTable::tests);
        test(EntityMotion::freeMotion);
        test(EntityMotion::floors);
        test(EntityMotion::projectileTests);
        test(VehicleTests::run);
        test(EntityMotion::hanging);
    }
    public static void main(String[] args) throws Exception {
        Path path = Path.of(args.length>0 ? args[0] : "build/entity_motion/ticks.bin");
        Files.createDirectories(path.getParent());
        setup();
        VehicleTests.surfaces = args.length>1 && args[1].equals("steer");
        if (!VehicleTests.surfaces) {
            RiderTable.write();
            VehicleTests.defaults();
        }
        try (var stream = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(path)))) {
            out = stream;
            out.writeInt(0x454d0004);
            if (VehicleTests.surfaces) test(VehicleTests::run);
            else tests();
            out.writeByte(0);
            out.writeInt(samples); out.writeInt(packets); out.writeInt(frames);
            out.writeInt(failures);
            if (failures>0) throw new AssertionError("오라클 실패 "+failures);
        }
        System.out.printf("samples %d packets %d display frames %d%n",samples,packets,frames);
    }
}

// 아기 때는 크기뿐 아니라 안장과 골반의 위치도 달라진다. 이 표는 entity_motion_riding.cpp 에 넣는다.
final class RiderTable {
    @SuppressWarnings({"unchecked","rawtypes"})
    static void tests() throws Exception {
        for (String model : List.of("oak_boat pig goat", "bamboo_raft pig chicken", "bamboo_chest_raft pig", "minecart villager",
                "horse zombie", "chicken zombie spider cave_spider", "llama armor_stand", "strider armor_stand", "slime armor_stand",
                "happy_ghast armor_stand armor_stand armor_stand armor_stand", "camel armor_stand pig", "hoglin piglin piglin piglin", "horse frostbite")) {
            EntityMotion.reset(false);
            var names = model.split(" ");
            var v = EntityMotion.spawn(names[0], 51);
            int[] ids = new int[names.length - 1];
            for (int i = 0; i < ids.length; ++i) {
                var r = EntityMotion.spawn(names[i + 1], ids[i] = 52 + i);
                if (List.of("zombie", "piglin", "frostbite").contains(names[i + 1])) EntityMotion.data(r, "BABY_ID", true);
            }
            EntityMotion.seat(51, ids);
            for (int id : ids) EntityMotion.sample(EntityMotion.world.getEntity(id));
            boolean camel = names[0].equals("camel");
            for (int t = 0; t < (camel ? 101 : 19); ++t) {
                if (t == 2 || t == 10) {
                    EntityMotion.packet(new ClientboundEntityPositionSyncPacket(51, PositionPath.of(new Vec3(t, 5.5, t - 3.2)), t * 18.7f, 13, t * -21.3f, false));
                    if (v instanceof LivingEntity) {
                        var scale = new AttributeInstance(Attributes.SCALE, x -> {});
                        scale.setBaseValue(t == 2 ? 1.375 : 0.79);
                        EntityMotion.packet(new ClientboundUpdateAttributesPacket(51, List.of(scale)));
                    }
                    if (names[0].equals("horse") || names[0].equals("llama")) EntityMotion.data(v, "ID_FLAGS", (byte)(t == 2 ? 32 : 0));
                    if (names[0].equals("slime")) {
                        var key = (EntityDataAccessor<Integer>)EntityMotion.field(v.getClass(), "ID_SIZE").get(null);
                        EntityMotion.packet(new ClientboundSetEntityDataPacket(51, List.of(SynchedEntityData.DataValue.create(key, t == 2 ? 4 : 2))));
                    }
                }
                if (t == 12 && v instanceof AgeableMob && !names[0].equals("slime")) EntityMotion.data(v, "BABY_ID", true);
                if (camel && (t == 2 || t == 45)) {
                    EntityMotion.data(v, "POSE", t == 2 ? Pose.SITTING : Pose.STANDING);
                    var key = net.minecraft.world.entity.animal.camel.Camel.LAST_POSE_CHANGE_TICK;
                    EntityMotion.packet(new ClientboundSetEntityDataPacket(51, List.of(SynchedEntityData.DataValue.create(key, t == 2 ? -2L : 45L))));
                }
                EntityMotion.tick();
            }
        }
    }

    private static String size(net.minecraft.world.entity.EntityDimensions d) {
        return "{" + d.width() + "f," + d.height() + "f," + d.eyeHeight() + "f}";
    }

    private static String point(net.minecraft.world.phys.Vec3 p) {
        return "{" + p.x + "," + p.y + "," + p.z + "}";
    }

    static void write() throws Exception {
        var types = net.minecraft.core.registries.BuiltInRegistries.ENTITY_TYPE;
        var table = new StringBuilder("constexpr RiderFacts riders[] = {\n");
        int n = 0;
        for (var type : types) {
            if (types.getId(type) != n++) throw new IllegalStateException("엔티티 차례");
            var e = EntityMotion.create(type);
            int flags = (e.isPickable() ? 1 : 0) | (e instanceof net.minecraft.world.entity.LivingEntity ? 2 : 0)
                | (e instanceof net.minecraft.world.entity.animal.Animal ? 4 : 0) | (e instanceof net.minecraft.world.entity.animal.equine.AbstractHorse ? 8 : 0)
                | (e instanceof net.minecraft.world.entity.monster.cubemob.AbstractCubeMob ? 16 : 0) | (e instanceof net.minecraft.world.entity.PathfinderMob ? 32 : 0)
                | (e instanceof net.minecraft.world.entity.vehicle.boat.AbstractBoat ? 64 : 0) | (e.is(net.minecraft.tags.EntityTypeTags.CAN_TURN_IN_BOATS) ? 128 : 0)
                | (e.isPushedByFluid() ? 0 : 256);
            int yaw = e instanceof net.minecraft.world.entity.Mob mob ? mob.getMaxHeadYRot() : -1;
            table.append("    {").append(flags).append(", ").append(yaw);
            if (e instanceof net.minecraft.world.entity.Mob mob) mob.setBaby(true);
            if (e instanceof net.minecraft.world.entity.decoration.ArmorStand stand) {
                var small = stand.getClass().getDeclaredMethod("setSmall", boolean.class);
                small.setAccessible(true);
                small.invoke(stand, true);
            }
            if (e instanceof net.minecraft.world.entity.LivingEntity l && l.isBaby()) {
                var d = l.getDimensions(net.minecraft.world.entity.Pose.STANDING);
                table.append(", ").append(l.getAgeScale()).append("f, ").append(size(d)).append(", ");
                table.append(point(d.attachments().get(net.minecraft.world.entity.EntityAttachment.VEHICLE, 0, 0))).append(", {");
                for (int i = 0; i < 4; ++i) {
                    var p = d.attachments().getNullable(net.minecraft.world.entity.EntityAttachment.PASSENGER, i, 0);
                    if (p == null) break;
                    table.append(i == 0 ? "" : ",").append(point(p));
                }
                table.append("}");
                if (e instanceof net.minecraft.world.entity.animal.camel.Camel)
                    table.append(", ").append(size(l.getDimensions(net.minecraft.world.entity.Pose.SITTING)));
            }
            table.append("}, // ").append(types.getKey(type).getPath()).append("\n");
        }
        var dir = java.nio.file.Files.createDirectories(java.nio.file.Path.of("build/entity_motion"));
        java.nio.file.Files.writeString(dir.resolve("riders.cpp"), table.append("};\n"));
    }
}
