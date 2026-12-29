// dev/tools/oracle.sh Effects build/effects/effects.tsv
import com.mojang.authlib.GameProfile;
import java.io.*;
import java.lang.reflect.Field;
import java.nio.file.*;
import java.util.*;
import java.util.function.Predicate;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.player.*;
import net.minecraft.client.resources.sounds.*;
import net.minecraft.core.*;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.particles.ParticleOptions;
import net.minecraft.core.registries.*;
import net.minecraft.core.registries.Registries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.network.PacketProcessor;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.game.ClientboundGameEventPacket;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.sounds.*;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.RandomSource;
import net.minecraft.world.*;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.damagesource.*;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.player.Input;
import net.minecraft.world.flag.FeatureFlags;
import net.minecraft.world.level.*;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.border.WorldBorder;
import net.minecraft.world.level.levelgen.Heightmap;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.phys.*;
import net.minecraft.world.phys.shapes.VoxelShape;
import net.minecraft.world.scores.Scoreboard;

@SuppressWarnings({"unchecked","rawtypes"})
public class Effects {
    // 사용 전 상태별로 같은 소리와 입자를 묶는다. 월드 난수로 음높이를 정하는 경우만 따로 기록한다.
    static final class EffectsLocal extends World {
        @Override public boolean setBlock(BlockPos pos,BlockState state,int flags,int limit) {
            return blocks.put(pos.asLong(),state)!=state;
        }
        @Override public net.minecraft.world.level.block.entity.BlockEntity getBlockEntity(BlockPos p) { return null; }
        @Override public void playSeededSound(Entity except,double x,double y,double z,Holder<SoundEvent> s,SoundSource src,float v,float p,long seed) {
            if (except==player) sounds.add(new Heard(s.value(),src,x,y,z,v,p));
        }
        static void extract(Path fixture) throws Exception {
            EffectsLocal w=empty(EffectsLocal.class);
            for (String key : List.of("registryAccess","minecraft","connection","isClientSide","levelData","clientLevelData"))
                set(w,key,field(World.class,key).get(world));
            set(w,"random",RandomSource.create(61));
            set(w,"soundSeedGenerator",RandomSource.create(95));
            w.blocks=new HashMap<>();
            w.sounds=new ArrayList<>();
            w.particles=new ArrayList<>();
            var pos=BlockPos.ZERO;
            var hit=new BlockHitResult(new Vec3(0.5,1.0,0.5),Direction.UP,pos,false);
            Map<String,StringBuilder> grouped=new LinkedHashMap<>();
            for (var s:Block.BLOCK_STATE_REGISTRY) {
                String type=s.getBlock().getClass().getSimpleName().replace("WeatheringCopper","");  // 산화하는 구리 문과 다락문도 문이다
                boolean varying=type.equals("DoorBlock")||type.equals("TrapDoorBlock")||type.equals("FenceGateBlock");
                if (!varying && !Set.of("ButtonBlock","ComparatorBlock","LeverBlock","CandleBlock","CandleCakeBlock").contains(type)) continue;
                w.sounds.clear();
                w.particles.clear();
                w.blocks.put(0L,s);
                var result=s.useItemOn(net.minecraft.world.item.ItemStack.EMPTY,w,player,InteractionHand.MAIN_HAND,hit);
                if (result instanceof InteractionResult.TryEmptyHandInteraction) s.useWithoutItem(w,player,hit);
                if (w.sounds.isEmpty() && w.particles.isEmpty()) continue;
                var spec=new StringBuilder();
                for (Heard h:w.sounds) {
                    if (h.source()!=SoundSource.BLOCKS || h.x()!=0.5 || h.y()!=0.5 || h.z()!=0.5) throw new AssertionError(h);
                    spec.append("S\t"+h.sound().location()+"\t"+h.volume()+"\t"+(varying?-1.0F:h.pitch())+"\t");
                }
                for (Spawn p:w.particles) {
                    int color=p.particle() instanceof net.minecraft.core.particles.DustParticleOptions ? 0xFF0000 : -1;
                    spec.append("P\t"+BuiltInRegistries.PARTICLE_TYPE.getKey(p.particle().getType())+"\t"+color+"\t"+
                        p.x()+"\t"+p.y()+"\t"+p.z()+"\t"+p.vx()+"\t"+p.vy()+"\t"+p.vz()+"\t");
                }
                grouped.computeIfAbsent(spec.toString(),key->new StringBuilder()).append("\t"+Block.getId(s));
            }
            try (var out=Files.newBufferedWriter(Path.of("data/effect_uses.tsv"))) {
                for (var row:grouped.entrySet()) out.write(row.getKey()+"B"+row.getValue()+"\n");
            }
            // 추출한 표와 별도로 다른 시드, 원점 밖 위치에서 실제 사용 경로를 거친다.
            try (var out=new PrintWriter(Files.newBufferedWriter(fixture))) {
                int tick=0;
                world.sounds.clear();
                world.particles.clear();
                w.sounds=world.sounds;
                w.particles=world.particles;
                pos=new BlockPos(4,1,5);
                hit=new BlockHitResult(Vec3.atCenterOf(pos).add(0,0.5,0),Direction.UP,pos,false);
                for (var group:grouped.values()) {
                    int id=Integer.parseInt(group.toString().strip().split("\\s+",2)[0]);
                    var state=Block.stateById(id);
                    w.blocks.clear();
                    w.blocks.put(pos.asLong(),state);
                    w.getRandom().setSeed(338L+tick*19L);
                    var result=state.useItemOn(net.minecraft.world.item.ItemStack.EMPTY,w,player,InteractionHand.MAIN_HAND,hit);
                    if (result instanceof InteractionResult.TryEmptyHandInteraction) state.useWithoutItem(w,player,hit);
                    recordTick(out,"B "+tick+" "+id);
                    ++tick;
                }
                player.setPos(4.375,1.0,4.625);
                player.setYRot(37.625F);
                player.setXRot(-16.875F);
                player.getRandom().setSeed(8917);
                for (String name:List.of("apple","dried_kelp","milk_bucket","honey_bottle","potion")) {
                    var id=net.minecraft.resources.Identifier.withDefaultNamespace(name);
                    var stack=BuiltInRegistries.ITEM.getValue(id).getDefaultInstance();
                    var food=stack.get(net.minecraft.core.component.DataComponents.CONSUMABLE);
                    player.setItemInHand(InteractionHand.MAIN_HAND,stack);
                    player.startUsingItem(InteractionHand.MAIN_HAND);
                    for (int remain=food.consumeTicks();remain>0;--remain) {
                        if (food.shouldEmitParticlesAndSounds(remain)) food.emitParticlesAndSounds(player.getRandom(),player,stack,5);
                        recordTick(out,"C "+tick+" "+id+" "+remain);
                        ++tick;
                    }
                    // 같은 완료 알림이 연이어 도착하면 첫 번째에서만 소모한다.
                    for (int repeat=0;repeat<2;++repeat) {
                        player.handleEntityEvent((byte)9);
                        recordTick(out,"F "+tick);
                        ++tick;
                    }
                }
                out.print("end "+tick+" "+player.getRandom().nextInt()+"\n");
                if (out.checkError()) throw new IOException("사용 효과 기록 실패");
            }
        }
    }
    static <T> T empty(Class<T> type) throws Exception {
        var u = Class.forName("sun.misc.Unsafe");
        var f = u.getDeclaredField("theUnsafe");
        f.setAccessible(true);
        return type.cast(u.getMethod("allocateInstance",Class.class).invoke(f.get(null), type));
    }
    static Field field(Class<?> type, String name) throws Exception {
        for (var c = type; c != null; c = c.getSuperclass()) {
            try {
                var f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {}
        }
        throw new NoSuchFieldException(name);
    }
    static void set(Object obj, String name, Object v) throws Exception {
        field(obj.getClass(),name).set(obj,v);
    }
    static Minecraft mc;
    static World world;
    static Wire wire;
    static Player player;
    static RegistryAccess.Frozen registries;
    record Heard(SoundEvent sound, SoundSource source, double x, double y, double z, float volume, float pitch) {}
    record Spawn(ParticleOptions particle, double x, double y, double z, double vx, double vy, double vz) {}
    static class World extends ClientLevel {
        float rain;
        boolean placing;
        @Override public float getRainLevel(float partial) { return rain; }
        @Override public net.minecraft.world.level.biome.Biome.Precipitation getPrecipitationAt(BlockPos p) {
            return net.minecraft.world.level.biome.Biome.Precipitation.RAIN;
        }
        @Override public boolean setBlock(BlockPos p,BlockState s,int flags,int limit) { blocks.put(p.asLong(),s); return true; }
        @Override public net.minecraft.world.level.block.entity.BlockEntity getBlockEntity(BlockPos p) { return null; }
        long time;
        Map<Long, BlockState> blocks;
        List<Heard> sounds;
        List<Spawn> particles;
        Heard requested;
        @Override public void addAlwaysVisibleParticle(ParticleOptions o,boolean force,double x,double y,double z,double dx,double dy,double dz) {
            addParticle(o,x,y,z,dx,dy,dz);
        }
        World() { super(null,null,null,null,0,0,null,0); }
        @Override public boolean isClientSide() { return true; }
        @Override public long getGameTime() { return time; }
        @Override public int getMinY() { return -64; }
        @Override public int getHeight() { return 384; }
        @Override public BlockPos getHeightmapPos(Heightmap.Types type, BlockPos p) { return new BlockPos(p.getX(),1,p.getZ()); }
        @Override public boolean isRainingAt(BlockPos p) { return false; }
        @Override public int getRawBrightness(BlockPos p,int skyDarken) { return 15-skyDarken; }
        @Override public boolean hasChunk(int x,int z) { return true; }
        @Override public BlockGetter getChunkForCollisions(int x,int z) { return this; }
        @Override public BlockState getBlockState(BlockPos p) { return blocks.getOrDefault(p.asLong(), Blocks.AIR.defaultBlockState()); }
        @Override public FluidState getFluidState(BlockPos p) { return getBlockState(p).getFluidState(); }
        @Override public List<Entity> getEntities(Entity e,AABB box,Predicate<? super Entity> test) { return List.of(); }
        @Override public List<VoxelShape> getEntityCollisions(Entity e,AABB box) { return List.of(); }
        @Override public void addParticle(ParticleOptions o,double x,double y,double z,double a,double b,double c) {
            particles.add(new Spawn(o,x,y,z,a,b,c));
        }
        @Override public void playLocalSound(double x,double y,double z,SoundEvent s,SoundSource source,float v,float p,boolean delay) {
            sounds.add(new Heard(s,source,x,y,z,v,p));
            getRandom().nextLong();
        }
        @Override public void playSeededSound(Entity except,double x,double y,double z,Holder<SoundEvent> s,SoundSource source,float v,float p,long seed) {
            requested = new Heard(s.value(),source,x,y,z,v,p);
            if (placing && except==player) { sounds.add(requested); return; }
            // 남의 피해음은 서버가 보내므로 실제 ClientLevel이 걸러내는지도 검사한다.
            super.playSeededSound(except,x,y,z,s,source,v,p,seed);
        }
    }
    static class Wire extends ClientPacketListener {
        Wire() { super(null,null,null); }
        @Override public boolean hasClientLoaded() { return true; }
        @Override public GameProfile getLocalGameProfile() { return new GameProfile(new UUID(0,1),"test"); }
        @Override public void send(Packet<?> packet) {}
    }
    static class Player extends LocalPlayer {
        Player(Minecraft client,World level,Wire listener) {
            super(client,level,listener,null,null,Input.EMPTY,false,null,null);
        }
        @Override public GameType gameMode() { return GameType.SURVIVAL; }
    }
    static <T> Registry<T> registry(HolderLookup.RegistryLookup<T> domain) {
        var r = new MappedRegistry<T>((net.minecraft.resources.ResourceKey)domain.key(),domain.registryLifecycle());
        domain.listElements().forEach(h -> Registry.register(r,h.key(),h.value()));
        return r.freeze();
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
            String key = r.key().identifier().getPath();
            if (key.endsWith("variant") || key.endsWith("archetype") || key.equals("damage_type") || key.equals("block_sound_set")) regs.add(registry(r));
        }
        registries = new RegistryAccess.ImmutableRegistryAccess(regs).freeze();
        Stubs.fill();
        mc = empty(Minecraft.class);
        set(mc,"instance",mc);
        set(mc,"options",empty(Options.class));
        set(mc,"packetProcessor",new PacketProcessor(Thread.currentThread()));
        wire = empty(Wire.class);
        world = empty(World.class);
        mc.level = world;
        set(wire,"level",world);
        set(wire,"minecraft",mc);
        set(wire,"enabledFeatures",FeatureFlags.VANILLA_SET);
        set(wire,"scoreboard",new Scoreboard());
        set(world,"registryAccess",registries);
        set(world,"minecraft",mc);
        set(world,"connection",wire);
        set(world,"isClientSide",true);
        set(world,"random",RandomSource.create(19));
        set(world,"soundSeedGenerator",RandomSource.create(23));
        set(world,"damageSources",new DamageSources(registries));
        var data = new ClientLevel.ClientLevelData(Difficulty.NORMAL,false,false);
        set(world,"levelData",data);
        set(world,"clientLevelData",data);
        set(world,"tickRateManager",new TickRateManager());
        set(world,"worldBorder",new WorldBorder());
        set(world,"environmentAttributes",EnvironmentAttributeSystem.builder().build());
        world.blocks = new HashMap<>();
        world.particles = new ArrayList<>();
        world.sounds = new ArrayList<>();
        mc.player = player = new Player(mc,world,wire);
    }
    static void blockSound(PrintWriter table, int id, BlockState state) {
        var s = state.getSounds(world);
        table.print(id+"\t"+s.volume()+"\t"+s.pitch());
        // 26.4 는 소리가 없을 수 있다. 26.3 이 없는 소리에 쓰던 이름을 그대로 쓴다
        for (var sound : List.of(s.breakSound(),s.stepSound(),s.placeSound(),s.hitSound(),s.fallSound()))
            table.print("\t"+sound.map(h->h.value().location().toString()).orElse("minecraft:intentionally_empty"));
        // 아홉째 칸: block_sound_set 의 이름. 서버가 그 등록부를 바꾸면 C++ 이 이것으로 다시 찾는다
        table.print("\t"+state.getSounds().map(k->k.identifier().toString()).orElse("-")+"\n");
    }
    static void blocks(PrintWriter table) throws IOException {
        for (Block b : BuiltInRegistries.BLOCK) blockSound(table,BuiltInRegistries.BLOCK.getId(b),b.defaultBlockState());
        try (var extra = new PrintWriter(Files.newBufferedWriter(Path.of("data/effect_state_sounds.tsv")))) {
            for (var state : Block.BLOCK_STATE_REGISTRY)
                if (!state.getSounds().equals(state.getBlock().defaultBlockState().getSounds())) blockSound(extra,Block.getId(state),state);
        }
    }
    static int damage(PrintWriter out,LivingEntity e,DamageSource src,long seed) {
        e.setPos(1.25,63.5,-3.75);
        e.getRandom().setSeed(seed);
        world.requested = null;
        world.sounds.clear();
        if (src != null) e.handleDamageEvent(src);
        else e.handleEntityEvent(EntityEvent.DEATH);
        int next = e.getRandom().nextInt();
        String name = src == null ? "-" : src.typeHolder().unwrapKey().get().identifier().toString();
        out.print("D "+BuiltInRegistries.ENTITY_TYPE.getId(e.getType())+" "+(e==player?1:0)+" "+name+" "+seed+" "+next+" "+world.sounds.size());
        for (var h : world.sounds)
            out.print(" "+h.sound.location()+" "+h.x+" "+h.y+" "+h.z+" "+h.volume+" "+h.pitch+" "+h.source.ordinal());
        out.print("\n");
        var r = RandomSource.create(seed);
        for (int n=0; n<256; n++) if (r.nextInt()==next) return n;
        throw new AssertionError(e.getType());
    }
    static void loop(PrintWriter table, Entity e, int kind, SoundInstance s, int duration) {
        table.print("K\t"+BuiltInRegistries.ENTITY_TYPE.getId(e.getType())+"\t"+kind+"\t"+s.getIdentifier()+"\t"+s.getSource().ordinal()
            +"\t"+(s.isLooping()?1:0)+"\t"+(s.canStartSilent()?1:0)+"\t"+(s.getAttenuation()==SoundInstance.Attenuation.NONE?1:0)+"\t"+duration+"\n");
    }
    static void incidental(PrintWriter table, EntityType<?> type, int kind, SoundEvent... sounds) {
        table.print("I\t"+BuiltInRegistries.ENTITY_TYPE.getId(type)+"\t"+kind+"\t"+sounds.length);
        for (var s : sounds) table.print("\t"+s.location());
        table.print("\n");
    }
    static void entities(PrintWriter table,PrintWriter out) throws Exception {
        movingSounds(out);
        levels(table,out);
        incidental(table,EntityTypes.WARDEN,1,SoundEvents.WARDEN_HEARTBEAT);
        incidental(table,EntityTypes.SNIFFER,2,SoundEvents.SNIFFER_SEARCHING);
        incidental(table,EntityTypes.COPPER_GOLEM,3,Arrays.stream(net.minecraft.world.level.block.WeatheringCopper.WeatherState.values())
            .map(s -> net.minecraft.world.entity.animal.golem.CopperGolemOxidationLevels.getOxidationLevel(s).spinHeadSound())
            .toArray(SoundEvent[]::new));
        incidental(table,EntityTypes.BREEZE,4,SoundEvents.BREEZE_WHIRL,SoundEvents.BREEZE_IDLE_GROUND,SoundEvents.BREEZE_IDLE_AIR);
        incidental(table,EntityTypes.ENDERMAN,5,SoundEvents.ENDERMAN_STARE);
        incidental(table,EntityTypes.GUARDIAN,6,SoundEvents.GUARDIAN_FLOP);
        incidental(table,EntityTypes.ELDER_GUARDIAN,6,SoundEvents.ELDER_GUARDIAN_FLOP);
        incidental(table,EntityTypes.ENDER_DRAGON,7,SoundEvents.ENDER_DRAGON_FLAP,SoundEvents.ENDER_DRAGON_GROWL);
        for (var kind : DamageEffects.values()) table.print("D\t"+kind.getSerializedName()+"\t"+kind.sound().location()+"\n");
        var types = BuiltInRegistries.ENTITY_TYPE;
        var sources = world.damageSources();
        long seed = 250131;
        for (var type : types) {
            Entity e = type == EntityTypes.PLAYER ? new RemotePlayer(world,new GameProfile(new UUID(0,23),"test")) {
                @Override public GameType gameMode() { return GameType.SURVIVAL; }
            } : type.create(world,new EntitySpawnRequest(EntitySpawnReason.LOAD,true));
            if (e == null) continue;
            if (e instanceof net.minecraft.world.entity.vehicle.minecart.AbstractMinecart cart)
                loop(table,e,1,new MinecartSoundInstance(cart),0);
            if (e instanceof net.minecraft.world.entity.animal.bee.Bee bee) {
                loop(table,e,2,new BeeFlyingSoundInstance(bee),0);
                loop(table,e,3,new BeeAggressiveSoundInstance(bee),0);
            }
            if (e instanceof net.minecraft.world.entity.monster.Guardian guardian)
                loop(table,e,4,new GuardianAttackSoundInstance(guardian),guardian.getAttackDuration());
            if (e instanceof net.minecraft.world.entity.animal.sniffer.Sniffer sniffer)
                loop(table,e,5,new SnifferSoundInstance(sniffer),0);
            int event = type==EntityTypes.EVOKER_FANGS?4:type==EntityTypes.ZOMBIE_VILLAGER?16:
                type==EntityTypes.ARMOR_STAND?32:type==EntityTypes.ARMADILLO?64:0;
            if (event!=0) {
                world.sounds.clear();
                e.setPos(1.25,63.5,-3.75);
                e.getRandom().setSeed(107);
                e.handleEntityEvent((byte)event);
                if (world.sounds.size()!=1) throw new AssertionError(type);
                var h = world.sounds.getFirst();
                table.print("E\t"+types.getId(type)+"\t"+event+"\t"+h.sound.location()+"\t"+h.source.ordinal()
                    +"\t"+(event==16?0:h.volume)+"\t"+(event==4 || event==16?0:h.pitch)+"\n");
                for (int n=3060; n<3064; ++n) {
                    world.sounds.clear();
                    e.getRandom().setSeed(n);
                    e.handleEntityEvent((byte)event);
                    out.print("E "+types.getId(type)+" "+event+" "+n+" "+e.getRandom().nextInt()+" "+world.sounds.size());
                    for (var sound:world.sounds) out.print(" "+sound.sound.location()+" "+sound.x+" "+sound.y+" "+sound.z+" "+sound.volume+" "+sound.pitch+" "+sound.source.ordinal());
                    out.print("\n");
                }
            }
            table.print("T\t"+types.getId(type)+"\t"+e.getSoundSource().ordinal());
            if (e instanceof LivingEntity living) {
                for (DamageSource src : new DamageSource[]{sources.generic(),null}) {
                    int n = damage(out,living,src,seed++);
                    Heard h = world.requested;
                    table.print("\t"+n+"\t"+(h==null?"-":h.sound.location())+"\t"+(h==null?0:h.volume));
                }
            }
            table.print("\n");
        }
        for (var entry : registries.lookupOrThrow(Registries.DAMAGE_TYPE).listElements().sorted(Comparator.comparing(h -> h.key().identifier())).toList())
            damage(out,player,new DamageSource(entry),seed++);
        damage(out,player,null,seed++);
        world.sounds.clear();
        world.particles.clear();
    }
    // 물에 든 상태. 26.4 는 wasTouchingWater 대신 EntityFluidInteraction 의 Tracker 가 들고 있다
    static void touchWater(Entity e,BlockPos at) throws Exception {
        var fluids=new EntityFluidInteraction();
        if (at!=null) {
            var make=EntityFluidInteraction.class.getDeclaredMethod("getOrCreateTrackerFor",Holder.class);
            make.setAccessible(true);
            var tracker=make.invoke(fluids,net.minecraft.world.level.material.Fluids.WATER.builtInRegistryHolder());
            set(tracker,"pos",at);
            set(tracker,"height",(double)world.getFluidState(at).getHeight(world,at));
        }
        set(e,"fluidInteraction",fluids);
    }
    static void movingSounds(PrintWriter out) throws Exception {
        var base = AbstractSoundInstance.class;
        var kinds = List.of(EntityTypes.MINECART,EntityTypes.BEE,EntityTypes.BEE,
                            EntityTypes.GUARDIAN,EntityTypes.SNIFFER,EntityTypes.ELDER_GUARDIAN);
        for (int i=0; i<kinds.size(); ++i) {
            var type = kinds.get(i);
            Entity e = type.create(world,new EntitySpawnRequest(EntitySpawnReason.LOAD,true));
            TickableSoundInstance s;
            if (e instanceof net.minecraft.world.entity.vehicle.minecart.AbstractMinecart cart)
                s = new MinecartSoundInstance(cart);
            else if (e instanceof net.minecraft.world.entity.animal.bee.Bee bee) {
                if (i==2) bee.setPersistentAngerEndTime(10000);
                s = i==2 ? new BeeAggressiveSoundInstance(bee) : new BeeFlyingSoundInstance(bee);
            } else if (e instanceof net.minecraft.world.entity.monster.Guardian guardian)
                s = new GuardianAttackSoundInstance(guardian);
            else {
                var sniffer = (net.minecraft.world.entity.animal.sniffer.Sniffer)e;
                var state = net.minecraft.world.entity.animal.sniffer.Sniffer.State.DIGGING;
                var setState = sniffer.getClass().getDeclaredMethod("setState",state.getClass());
                setState.setAccessible(true);
                setState.invoke(sniffer,state);
                s = new SnifferSoundInstance(sniffer);
            }
            for (int t=1; t<=(i==3 || i==5 ? 85 : 20); ++t) {
                e.setPos(1.0+t*0.1,9.25+t*0.01,4.375-t*0.01);
                e.setDeltaMovement(t==1 ? 0 : t==2 ? 0.0099 : t==3 ? 0.01 : (t-3)*0.1,0.125,0);
                if (e instanceof net.minecraft.world.entity.monster.Guardian guardian)
                    set(e,"clientSideAttackTime",Math.min(t,guardian.getAttackDuration()));
                s.tick();
                if (s.isStopped()) throw new AssertionError(type);
                out.print("K "+i+" "+BuiltInRegistries.ENTITY_TYPE.getId(type)+" "+t+" "+s.getIdentifier()
                    +" "+s.getX()+" "+s.getY()+" "+s.getZ()+" "+field(base,"volume").getFloat(s)
                    +" "+field(base,"pitch").getFloat(s)+" "+s.getSource().ordinal()+"\n");
            }
        }
    }
    static class DirectSounds extends net.minecraft.client.sounds.SoundManager {
        DirectSounds() { super(null); }
        @Override public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance s) {
            try {
                var sound = SoundEvent.createVariableRangeEvent(s.getIdentifier());
                world.sounds.add(new Heard(sound,s.getSource(),s.getX(),s.getY(),s.getZ(),
                    field(s.getClass(),"volume").getFloat(s),field(s.getClass(),"pitch").getFloat(s)));
            } catch (Exception ex) { throw new AssertionError(ex); }
            return net.minecraft.client.sounds.SoundEngine.PlayResult.NOT_STARTED;
        }
    }
    static void levels(PrintWriter table, PrintWriter out) throws Exception {
        var handler = new net.minecraft.client.renderer.LevelEventHandler(mc,world);
        var oldRenderer = mc.gameRenderer;
        var oldSound = mc.getSoundManager();
        set(mc,"soundManager",empty(DirectSounds.class));
        set(mc,"gameRenderer",empty(net.minecraft.client.renderer.GameRenderer.class));
        var camera = empty(Camera.class);
        set(mc.gameRenderer,"mainCamera",camera);
        set(camera,"initialized",true);
        set(camera,"position",Vec3.ZERO);
        var pos = new BlockPos(3,44,-7);
        // 원본이 고른 음높이와 난수 소비량을 독립된 시드들로 분류한다.
        for (int id=1000; id<1059; ++id) {
            if (id==1009 || id==1010 || id==1011) continue;
            boolean global = id==1023 || id==1028 || id==1038;
            String row = null;
            for (int i=0; i<4; ++i) {
                int seed=21503*id+i;
                world.sounds.clear();
                world.getRandom().setSeed(seed);
                if (global) handler.globalLevelEvent(id,pos,0);
                else handler.levelEvent(id,pos,0);
                if (world.sounds.isEmpty()) break;
                if (world.sounds.size()!=1) throw new AssertionError(id);
                var h = world.sounds.getFirst();
                int next = world.getRandom().nextInt();
                var r = RandomSource.create(seed);
                float a = r.nextFloat(), b = r.nextFloat();
                int mode = h.pitch==1+(a-b)*0.2f ? 1 : h.pitch==a*0.1f+0.9f ? 2 :
                    h.pitch==0.4f/(a*0.4f+0.8f) ? 3 : h.pitch==a*0.4f+0.8f ? 4 : 0;
                String sample = "L\t"+id+"\t"+h.sound.location()+"\t"+h.source.ordinal()+"\t"+h.volume+"\t"+mode+"\t"+(mode==0?h.pitch:0)+"\t"+(global?1:0);
                if (row!=null && !row.equals(sample)) throw new AssertionError(sample);
                row = sample;
                out.print((global?"G ":"L ")+id+" "+seed+" "+next+" "+h.sound.location()+" "+h.x+" "+h.y+" "+h.z+" "+h.volume+" "+h.pitch+" "+h.source.ordinal()+"\n");
            }
            if (row!=null) table.print(row+"\n");
        }
        world.sounds.clear();
        set(mc,"gameRenderer",oldRenderer);
        set(mc,"soundManager",oldSound);
    }
    static class AmbientTest extends net.minecraft.client.sounds.SoundManager {
        static class Dark extends World {
            @Override public int getBrightness(LightLayer layer, BlockPos at) { return 0; }
        }
        static class Diver extends Player {
            boolean wet;
            Diver() { super(Effects.mc,Effects.world,Effects.wire); }
            @Override public boolean isEyeInFluid(net.minecraft.tags.TagKey<net.minecraft.world.level.material.Fluid> fluid) {
                return wet && fluid == net.minecraft.tags.FluidTags.WATER;
            }
            void update(boolean below) { wet = below; updateIsUnderwater(); }
        }
        AmbientTest() { super(null); }
        List<net.minecraft.client.resources.sounds.SoundInstance> starts;
        List<net.minecraft.client.resources.sounds.BiomeAmbientSoundsHandler.LoopSoundInstance> loops;
        @Override public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance s) {
            starts.add(s);
            if (s instanceof net.minecraft.client.resources.sounds.BiomeAmbientSoundsHandler.LoopSoundInstance loop) loops.add(loop);
            return net.minecraft.client.sounds.SoundEngine.PlayResult.STARTED;
        }
        static void run(PrintWriter out) throws Exception {
            var biomes = VanillaRegistries.createWorldLookup().lookupOrThrow(Registries.BIOME);
            var a = biomes.getOrThrow(net.minecraft.world.level.biome.Biomes.BASALT_DELTAS).value().getAttributes();
            var b = biomes.getOrThrow(net.minecraft.world.level.biome.Biomes.CRIMSON_FOREST).value().getAttributes();
            var key = net.minecraft.world.attribute.EnvironmentAttributes.AMBIENT_SOUNDS;
            var attrs = EnvironmentAttributeSystem.builder().addPositionalLayer(key,
                (base,pos,weights) -> (pos.y < 64 ? a : b).applyModifier(key,base)).build();
            var dark = empty(Dark.class);
            set(dark,"environmentAttributes",attrs);
            set(dark,"random",RandomSource.create(1793341L));
            var p = new Player(mc,world,wire);
            set(p,"level",dark);
            var listener = empty(AmbientTest.class);
            listener.starts = new ArrayList<>();
            listener.loops = new ArrayList<>();
            var handler = new net.minecraft.client.resources.sounds.BiomeAmbientSoundsHandler(p,listener);
            var volume = field(net.minecraft.client.resources.sounds.AbstractSoundInstance.class,"volume");
            var pitch = field(net.minecraft.client.resources.sounds.AbstractSoundInstance.class,"pitch");
            for (int i=0;i<6400;i++) {
                p.setPos(2.25,i<50 || (i>=70 && i<130) ? 32.5 : 64.75,3.125);
                listener.starts.clear();
                handler.tick();
                StringBuilder events = new StringBuilder();
                for (var s : listener.starts)
                    events.append(" "+s.getIdentifier()+" "+s.getX()+" "+s.getY()+" "+s.getZ()+" "+volume.getFloat(s)+" "+pitch.getFloat(s)+" "+s.getSource().ordinal());
                float v0=0,v1=0;
                for (var it=listener.loops.iterator();it.hasNext();) {
                    var loop=it.next();
                    loop.tick();
                    if (loop.isStopped()) it.remove();
                    else if (loop.getIdentifier().getPath().contains("basalt_deltas")) v0=volume.getFloat(loop);
                    else if (loop.getIdentifier().getPath().contains("crimson_forest")) v1=volume.getFloat(loop);
                    else throw new AssertionError(loop);
                }
                out.print("A "+i+" "+handler.getMoodiness()+" "+v0+" "+v1+" "+listener.starts.size()+events+"\n");
            }
            dark.getRandom().setSeed(1807L);
            dark.sounds = new ArrayList<>();
            listener.loops.clear();
            var diver = new Diver();
            set(diver,"level",dark);
            diver.setPos(2.25,32.5,3.125);
            var water = new net.minecraft.client.resources.sounds.UnderwaterAmbientSoundHandler(diver,listener);
            var biome = new net.minecraft.client.resources.sounds.BiomeAmbientSoundsHandler(diver,listener);
            var saved = mc.getSoundManager();
            set(mc,"soundManager",listener);
            net.minecraft.client.resources.sounds.UnderLiquidAmbientSoundInstance loop = null;
            try {
                for (int i=0;i<1152;++i) {
                    dark.sounds.clear();
                    listener.starts.clear();
                    diver.update((i>=4 && i<60) || (i>=88 && i<1110));
                    water.tick();
                    biome.tick();
                    StringBuilder events = new StringBuilder();
                    for (var h : dark.sounds)
                        events.append(" "+h.sound.location()+" "+h.x+" "+h.y+" "+h.z+" "+h.volume+" "+h.pitch+" "+h.source.ordinal());
                    for (var s : listener.starts) {
                        events.append(" "+s.getIdentifier()+" "+s.getX()+" "+s.getY()+" "+s.getZ()+" "+volume.getFloat(s)+" "+pitch.getFloat(s)+" "+s.getSource().ordinal());
                        if (s instanceof net.minecraft.client.resources.sounds.UnderLiquidAmbientSoundInstance l) loop=l;
                    }
                    if (loop!=null) {
                        loop.tick();
                        if (loop.isStopped()) loop=null;
                    }
                    float v = loop==null ? 0 : volume.getFloat(loop);
                    out.print("U "+i+" "+v+" "+(dark.sounds.size()+listener.starts.size())+events+"\n");
                }
            } finally {
                set(mc,"soundManager",saved);
            }
        }
    }
    public static void main(String[] args) throws Exception {
        seedParticles();
        setup();
        Path file = Path.of(args.length>0?args[0]:"build/effects/effects.tsv");
        Files.createDirectories(file.toAbsolutePath().getParent());
        try (var out = new PrintWriter(Files.newBufferedWriter(file))) {
            try (var table = new PrintWriter(Files.newBufferedWriter(Path.of("data/block_sounds.tsv")))) { blocks(table); }
            try (var table = new PrintWriter(Files.newBufferedWriter(Path.of("data/effect_entities.tsv")))) { entities(table,out); }
            EffectsLocal.extract(file.resolveSibling("use.tsv"));
            extra(out);
            tickScript(file.resolveSibling("ticks.tsv"));
        }
        System.exit(0);
    }
    static void extra(PrintWriter out) throws Exception {
        properties();
        actions(out);
        AmbientTest.run(out);
    }
    static void tickScript(Path file) throws Exception {
        set(world,"dimensionTypeRegistration",VanillaRegistries.createWorldLookup().lookupOrThrow(Registries.DIMENSION_TYPE).listElements()
            .filter(d->d.key().identifier().getPath().equals("overworld")).findFirst().orElseThrow());
        var at=new BlockPos(6,1,7);
        var state=Blocks.CAMPFIRE.defaultBlockState();
        var fire=new net.minecraft.world.level.block.entity.CampfireBlockEntity(at,state);
        var mite=EntityTypes.ENDERMITE.create(world,new EntitySpawnRequest(EntitySpawnReason.LOAD,true));
        var particleRandom=RandomSource.create(5173);
        var pos=new BlockPos.MutableBlockPos();
        world.rain=0;
        world.getRandom().setSeed(3717);
        world.blocks.clear();
        world.sounds.clear();
        world.particles.clear();
        for (int x=0;x<16;x++) for (int z=0;z<16;z++)
            world.blocks.put(new BlockPos(x,1,z).asLong(),Blocks.TORCH.defaultBlockState());
        world.blocks.put(at.asLong(),state);
        try (var trace=new PrintWriter(Files.newBufferedWriter(file))) {
            for (int t=0;t<80;t++) {
                world.time=t;
                mite.setPos(6.375,3,6.75);
                mite.setDeltaMovement(Vec3.ZERO);
                mite.getRandom().setSeed(8099+t);
                mite.aiStep();
                net.minecraft.world.level.block.entity.CampfireBlockEntity.particleTick(world,at,state,fire);
                for (int i=0;i<667;i++) {
                    world.doAnimateTick(8,2,8,16,particleRandom,null,pos);
                    world.doAnimateTick(8,2,8,32,particleRandom,null,pos);
                }
                recordTick(trace,"J "+t+" "+world.getRandom().nextInt());
            }
            var testPos=new BlockPos(4,1,5);
            for (int n=0;n<=24;++n) {
                var note=Blocks.NOTE_BLOCK.defaultBlockState().setValue(net.minecraft.world.level.block.NoteBlock.NOTE,n);
                world.blocks.put(testPos.asLong(),note);
                if (!note.triggerEvent(world,testPos,0,0)) throw new AssertionError(note);
                recordTick(trace,"N "+(80+n)+" "+world.getRandom().nextInt()+" "+Block.getId(note));
            }
            var sprint=Entity.class.getDeclaredMethod("spawnSprintParticle");
            sprint.setAccessible(true);
            world.blocks.put(testPos.asLong(),Blocks.STONE.defaultBlockState());
            player.setPos(4.25,2,5.625);
            player.getRandom().setSeed(10891);
            for (int i=0;i<8;++i) {
                player.setDeltaMovement(.03125*i,0,-.125);
                sprint.invoke(player);
                recordTick(trace,"S "+(105+i)+" "+player.getRandom().nextInt());
                player.setPos(4.25+(i+1)*.0625,2,5.625);
            }
        }
    }
    static void properties() throws Exception {
        var burn=Blocks.FIRE.getClass().getDeclaredMethod("canBurn",BlockState.class);
        burn.setAccessible(true);
        try (var table=Files.newBufferedWriter(Path.of("data/effect_properties.tsv"))) {
            for (var state:Block.BLOCK_STATE_REGISTRY) if ((boolean)burn.invoke(Blocks.FIRE,state))
                table.write("F\t"+Block.getId(state)+"\t1\n");
            var cls=Class.forName("net.minecraft.world.entity.monster.illager.SpellcasterIllager$IllagerSpell");
            for (var spell:cls.getEnumConstants()) {
                var rgb=(double[])field(cls,"spellColor").get(spell);
                var c=net.minecraft.core.particles.ColorParticleOption.create(net.minecraft.core.particles.ParticleTypes.ENTITY_EFFECT,
                    (float)rgb[0],(float)rgb[1],(float)rgb[2]);
                table.write("S\t"+field(cls,"id").getInt(spell)+"\t"+field(c.getClass(),"color").getInt(c)+"\n");
            }
        }
    }
    // 입자마다 새 난수 생성기를 만들 때 시드만 고정한다.
    static void seedParticles() throws Exception {
        var anchor=net.minecraft.client.particle.SpriteSet.class;
        var cf=java.lang.classfile.ClassFile.of();
        var random=java.lang.constant.ClassDesc.of("net.minecraft.util.RandomSource");
        try (var in=anchor.getResourceAsStream("Particle.class")) {
            byte[] bytes=cf.transformClass(cf.parse(in.readAllBytes()),
                java.lang.classfile.ClassTransform.transformingMethodBodies((b,ins)->{
                    if (ins instanceof java.lang.classfile.instruction.InvokeInstruction call &&
                        call.owner().asSymbol().equals(random) && call.name().equalsString("create") && call.typeSymbol().parameterCount()==0)
                        b.ldc(3049L).invokestatic(random,"create",java.lang.constant.MethodTypeDesc.of(random,java.lang.constant.ConstantDescs.CD_long),true);
                    else b.with(ins);
                }));
            java.lang.invoke.MethodHandles.privateLookupIn(anchor,java.lang.invoke.MethodHandles.lookup()).defineClass(bytes);
        }
    }

    static class Debris extends net.minecraft.client.particle.ParticleEngine {
        Debris(){ super(null,null); }
        @Override public void add(net.minecraft.client.particle.Particle p) {
            try {
                Class<?> c=p.getClass();
                world.particles.add(new Spawn(null, field(c,"x").getDouble(p),field(c,"y").getDouble(p),field(c,"z").getDouble(p),
                    field(c,"xd").getDouble(p),field(c,"yd").getDouble(p),field(c,"zd").getDouble(p)));
            } catch (Exception ex) { throw new AssertionError(ex); }
        }
    }
    static class Audio extends net.minecraft.client.sounds.SoundManager {
        Audio(){ super(null); }
        @Override public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance s) {
            try {
                var base=net.minecraft.client.resources.sounds.AbstractSoundInstance.class;
                world.sounds.add(new Heard(BuiltInRegistries.SOUND_EVENT.getValue(s.getIdentifier()),s.getSource(),s.getX(),s.getY(),s.getZ(),
                    field(base,"volume").getFloat(s),field(base,"pitch").getFloat(s)));
            } catch (Exception ex) { throw new AssertionError(ex); }
            return net.minecraft.client.sounds.SoundEngine.PlayResult.STARTED;
        }
    }
    @SuppressWarnings("deprecation")
    static void devices() throws Exception {
        var sprite=empty(net.minecraft.client.renderer.texture.TextureAtlasSprite.class);
        var contents=empty(net.minecraft.client.renderer.texture.SpriteContents.class);
        set(contents,"transparency",com.mojang.blaze3d.platform.Transparency.NONE);
        set(sprite,"contents",contents);
        set(sprite,"atlasLocation",net.minecraft.client.renderer.texture.TextureAtlas.LOCATION_BLOCKS);
        var mat=new net.minecraft.client.resources.model.sprite.Material.Baked(sprite,false);
        var mm=empty(net.minecraft.client.resources.model.ModelManager.class);
        set(mm,"blockStateModelSet",new net.minecraft.client.renderer.block.BlockStateModelSet(Map.of(),null) {
            @Override public net.minecraft.client.resources.model.sprite.Material.Baked getParticleMaterial(BlockState s) { return mat; }
        });
        set(mc,"modelManager",mm);
        set(mc,"blockColors",net.minecraft.client.color.block.BlockColors.createDefault());
        set(mc,"particleEngine",empty(Debris.class));
        set(mc,"soundManager",empty(Audio.class));
        var gr=empty(net.minecraft.client.renderer.GameRenderer.class);
        var cam=empty(Camera.class);
        set(cam,"position",new Vec3(8.5,2.5,8.5));
        set(gr,"mainCamera",cam);
        set(mc,"gameRenderer",gr);
        for (String key:List.of("weatherRadius","particles")) {
            var option=empty(OptionInstance.class);
            set(option,"value",key.equals("particles")?net.minecraft.server.level.ParticleStatus.ALL:6);
            set(mc.options,key,option);
        }
    }
    static void recordTick(PrintWriter out,String key) {
        out.print(key+" "+world.sounds.size());
        for (var h:world.sounds)
            out.print(" "+h.sound.location()+" "+h.x+" "+h.y+" "+h.z+" "+h.volume+" "+h.pitch+" "+h.source.ordinal());
        out.print(" "+world.particles.size());
        for (var p:world.particles)
            out.print(" "+(p.particle==null ? "minecraft:block" : BuiltInRegistries.PARTICLE_TYPE.getKey(p.particle.getType()))+
                " "+p.x+" "+p.y+" "+p.z+" "+p.vx+" "+p.vy+" "+p.vz);
        out.print("\n");
        world.sounds.clear();
        world.particles.clear();
    }
    static void actions(PrintWriter out) throws Exception {
        devices();
        player=new Player(mc,world,wire);
        mc.player=player;
        var events=new net.minecraft.client.renderer.LevelEventHandler(mc,world);
        var blocks=List.of(Blocks.STONE,Blocks.DIRT,Blocks.SAND,Blocks.OAK_PLANKS,Blocks.GRAVEL,Blocks.GLASS,
            BuiltInRegistries.BLOCK.getValue(net.minecraft.resources.Identifier.withDefaultNamespace("white_wool")),
            Blocks.GOLD_BLOCK,Blocks.BONE_BLOCK,Blocks.MOSS_BLOCK,Blocks.SLIME_BLOCK,Blocks.HONEY_BLOCK,Blocks.SNOW_BLOCK,
            Blocks.NETHER_BRICKS,Blocks.MUD,Blocks.CALCITE,Blocks.TUFF,Blocks.DEEPSLATE,Blocks.BASALT,Blocks.GLOWSTONE,
            Blocks.SCULK,Blocks.MAGMA_BLOCK,Blocks.AMETHYST_BLOCK,Blocks.SOUL_SAND,Blocks.PACKED_ICE,
            Blocks.WARPED_PLANKS,BuiltInRegistries.BLOCK.getValue(net.minecraft.resources.Identifier.withDefaultNamespace("copper_block")),Blocks.BRICKS,Blocks.OBSIDIAN,Blocks.NETHERRACK);
        BlockPos at=new BlockPos(4,1,5);
        world.blocks.put(at.below().asLong(),Blocks.STONE.defaultBlockState());
        world.getRandom().setSeed(715);
        world.sounds.clear();
        world.particles.clear();
        player.setPos(2,1,2);
        int index=0;
        for (var b:blocks) {
            var s=b.defaultBlockState();
            int id=Block.getId(s);
            world.blocks.put(at.asLong(),s);
            int side=index++%6;
            world.addBreakingBlockEffects(at,Direction.from3DDataValue(side),true);
            recordTick(out,"H "+id+" "+side);
            events.levelEvent(2001,at,id);
            recordTick(out,"B "+id);
            world.blocks.remove(at.asLong());
            var stack=b.asItem().getDefaultInstance();
            var hit=new BlockHitResult(Vec3.atBottomCenterOf(at),Direction.UP,at.below(),false);
            var context=new net.minecraft.world.item.context.BlockPlaceContext(player,InteractionHand.MAIN_HAND,stack,hit);
            world.placing=true;
            if (!((net.minecraft.world.item.BlockItem)b.asItem()).place(context).consumesAction()) throw new AssertionError(b);
            world.placing=false;
            recordTick(out,"P "+Block.getId(world.getBlockState(at)));
        }
        world.blocks.clear();
        player.setPos(.5,1,.5);
        player.getRandom().setSeed(8683);
        var move=Entity.class.getDeclaredMethod("applyMovementEmissionAndPlaySound",Entity.MovementEmission.class,Vec3.class,BlockPos.class,BlockState.class);
        move.setAccessible(true);
        for (var tag:List.of(net.minecraft.tags.BlockTags.CLIMBABLE,net.minecraft.tags.BlockTags.INSIDE_STEP_SOUND_BLOCKS,
                           net.minecraft.tags.BlockTags.COMBINATION_STEP_SOUND_BLOCKS,net.minecraft.tags.BlockTags.CRYSTAL_SOUND_BLOCKS)) {
            var ids=BuiltInRegistries.BLOCK.getOrThrow(tag);
            out.print("T "+tag.location()+" "+ids.size());
            for (var id:ids) out.print(" "+BuiltInRegistries.BLOCK.getId(id.value()));
            out.print("\n");
        }
        var path=new ArrayList<>(blocks);
        path.addAll(List.of(Blocks.AMETHYST_BLOCK,Blocks.AMETHYST_BLOCK,Blocks.AMETHYST_BLOCK,Blocks.SOUL_SOIL,Blocks.LADDER,
                            Blocks.WATER,Blocks.WATER,Blocks.WATER,Blocks.WATER));
        int t=0;
        for (var b:path) {
            ++t;
            var p=new BlockPos(t*2,0,0);
            var s=b.defaultBlockState();
            world.blocks.put(p.asLong(),s);
            boolean wet=b==Blocks.WATER;
            var cover=t==3?Blocks.SNOW:t==5?BuiltInRegistries.BLOCK.getValue(net.minecraft.resources.Identifier.withDefaultNamespace("red_carpet")):wet?Blocks.WATER:Blocks.AIR;
            world.blocks.put(p.above().asLong(),cover.defaultBlockState());
            player.setPos(t*2+.5,1,.5);
            player.setOnGround(!wet);
            player.tickCount=t;
            touchWater(player,wet?p.above():null);
            player.setDeltaMovement(2,0,0);
            if (wet && t==path.size()-3) {
                var splash=Entity.class.getDeclaredMethod("doWaterSplashEffect");
                splash.setAccessible(true);
                player.setPos((t-1)*2+.5,1,.5);  // 26.4 는 움직이기 전에 한 번만 유체를 본다 (Entity.baseTick)
                splash.invoke(player);
                player.setPos(t*2+.5,1,.5);
            }
            move.invoke(player,Entity.MovementEmission.SOUNDS,new Vec3(2,0,0),p,s);
            recordTick(out,"W "+t+" "+Block.getId(s)+" "+Block.getId(cover.defaultBlockState()));
        }
        world.blocks.clear();
        for (int x=0;x<16;x++) for (int z=0;z<16;z++) world.blocks.put(new BlockPos(x,0,z).asLong(),
            ((x+z)%3==0?Blocks.MAGMA_BLOCK:Blocks.STONE).defaultBlockState());
        for (t=1;t<=60;t++) {
            world.time=t;
            world.rain=t/60.0f;
            world.tickWeatherEffects();
            recordTick(out,"R "+t+" "+world.rain);
        }
        player.setPos(2.125,3,5.625);
        world.placing=true;
        world.getRandom().setSeed(17371);
        for (int i=0;i<4;++i) {
            var event=i==0 ? ClientboundGameEventPacket.PLAY_ARROW_HIT_SOUND :
                i==1 ? ClientboundGameEventPacket.PUFFER_FISH_STING : ClientboundGameEventPacket.GUARDIAN_ELDER_EFFECT;
            wire.handleGameEvent(new ClientboundGameEventPacket(event,i==3?1f:0f));
            recordTick(out,"Y "+i+" "+world.getRandom().nextInt());
        }
        world.placing=false;
    }
}
