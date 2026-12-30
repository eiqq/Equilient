// dev/tools/oracle.sh Sight data/sight_effects.tsv build/sight/answers.tsv
import java.io.*;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.gui.Gui;
import net.minecraft.client.gui.Hud;
import net.minecraft.client.gui.components.*;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.fog.FogRenderer;
import net.minecraft.client.renderer.fog.FogData;
import net.minecraft.client.renderer.fog.environment.*;
import net.minecraft.client.renderer.state.LightmapRenderState;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Holder;
import net.minecraft.core.registries.*;
import net.minecraft.core.registries.Registries;
import net.minecraft.network.PacketProcessor;
import net.minecraft.network.chat.Component;
import net.minecraft.network.protocol.game.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.util.Mth;
import net.minecraft.util.RandomSource;
import net.minecraft.world.*;
import net.minecraft.world.attribute.*;
import static net.minecraft.world.attribute.EnvironmentAttributes.*;
import net.minecraft.world.effect.*;
import net.minecraft.world.entity.Entity;
import net.minecraft.world.level.LightLayer;
import net.minecraft.world.level.biome.Biome;
import net.minecraft.world.level.dimension.*;
import net.minecraft.world.level.lighting.*;
import net.minecraft.world.level.material.FogType;
import net.minecraft.world.phys.Vec3;
import org.joml.Vector3f;
import org.joml.Vector3fc;
import org.joml.Vector4f;
import org.joml.Vector4fc;

public class Sight {
    static PrintWriter out;
    static void put(Object... values) {
        for (Object o : values) {
            if (o instanceof Vector3fc v) put(v.x(),v.y(),v.z());
            else if (o instanceof Vector4fc v) put(v.x(),v.y(),v.z(),v.w());
            else {
                if (o instanceof Float f) out.print(Float.floatToRawIntBits(f));
                else if (o instanceof Boolean b) out.print(b ? 1 : 0);
                else out.print(o);
                out.print('\t');
            }
        }
    }
    static void line(Object... values) { put(values); out.print('\n'); }

    // 창과 GPU를 만들지 않고 읽히는 필드만 채운다.
    static Field field(Object o, String name) throws Exception {
        for (Class<?> c = o instanceof Class<?> k ? k : o.getClass(); c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {}
        }
        throw new NoSuchFieldException(name);
    }
    static Object get(Object o, String name) throws Exception { return field(o,name).get(o instanceof Class<?> ? null : o); }
    static void set(Object o, String name, Object v) throws Exception { field(o,name).set(o instanceof Class<?> ? null : o,v); }
    static <T> T blank(Class<T> type) throws Exception {
        Class<?> u = Class.forName("sun.misc.Unsafe");
        return type.cast(u.getMethod("allocateInstance",Class.class).invoke(get(u,"theUnsafe"),type));
    }

    static class P extends LocalPlayer {
        P() { super(null,null,null,null,null,null,false,null,null); }
        boolean wet, spectator, invisible;
        public boolean isEyeInFluid(net.minecraft.tags.TagKey<net.minecraft.world.level.material.Fluid> tag) { return wet; }
        public boolean isSpectator() { return spectator; }
        public boolean isSleeping() { return false; }
        public boolean isDeadOrDying() { return false; }
        public boolean isInvisible() { return invisible; }
        net.minecraft.world.scores.PlayerTeam team;
        public net.minecraft.world.scores.PlayerTeam getTeam() { return team; }
        public Holder<net.minecraft.world.entity.EntityType<?>> typeHolder() { return net.minecraft.world.entity.EntityTypes.PLAYER.builtInRegistryHolder(); }  // canBeAffected 가 면역 태그를 본다 (26.4 에서 final)
        protected void onEffectAdded(MobEffectInstance e, Entity source) {}
        protected void onEffectUpdated(MobEffectInstance e, boolean refresh, Entity source) {}
    }
    static class Probe extends EnvironmentAttributeProbe {
        Map<EnvironmentAttribute<?>,Object> values = new IdentityHashMap<>();
        @SuppressWarnings("unchecked")
        public <T> T getValue(EnvironmentAttribute<T> key, float partial) {
            return (T)Objects.requireNonNull(values.get(key),key::toString);
        }
    }
    static class Lens extends Camera {
        FogType fluid;
        final Probe probe = new Probe();
        final Vector3f look = new Vector3f();
        Vec3 pos;
        public void tick() {}
        public FogType getFogType() { return fluid; }
        public Vector3fc forwardVector() { return look; }
        public Vec3 position() { return pos; }
        public EnvironmentAttributeProbe attributeProbe() { return probe; }
    }
    static class Layer<M extends DataLayerStorageMap<M>, S extends LayerLightSectionStorage<M>> extends LightEngine<M,S> {
        Layer() { super(null,null); }
        int value;
        public int getLightValue(BlockPos pos) { return value; }
        public void propagateLightSources(net.minecraft.world.level.ChunkPos pos) {}
        protected void checkNode(long node) {}
        protected void propagateIncrease(long node,long data,int level) {}
        protected void propagateDecrease(long node,long data) {}
    }
    static class Light extends LevelLightEngine {
        Light() { super(null,false,false); }
        Layer<?,?> sky, block;
        public LayerLightEventListener getLayerListener(LightLayer kind) { return kind==LightLayer.SKY ? sky : block; }
    }
    static class World extends ClientLevel {
        World() { super(null,null,null,null,0,0,null,0); }
        int min;
        float rain, thunder;
        Light light;
        Holder<Biome> biome;
        public Entity getEntity(int id) { return id == 19 ? p : null; }
        public net.minecraft.world.level.block.state.BlockState getBlockState(BlockPos pos) {
            return net.minecraft.world.level.block.Blocks.AIR.defaultBlockState();
        }
        public void playLocalSound(double x,double y,double z,net.minecraft.sounds.SoundEvent event,net.minecraft.sounds.SoundSource type,
                                   float volume,float pitch,boolean delay) {}
        public int getMinY() { return min; }
        public Holder<Biome> getBiome(BlockPos pos) { return biome; }
        public LevelLightEngine getLightEngine() { return light; }
        public float getRainLevel(float t) { return rain; }
        public float getThunderLevel(float t) { return thunder; }
    }
    record Delta(float t, float d) implements DeltaTracker {
        public float getGameTimeDeltaTicks() { return d; }
        public float getGameTimeDeltaPartialTick(boolean ignore) { return t; }
        public float getRealtimeDeltaTicks() { return d; }
    }
    static Minecraft mc;
    static P p;
    static World w;
    static Lens lens;
    static BossHealthOverlay bars;
    static GameRenderer game;
    static LightmapRenderStateExtractor lights;
    static ClientPacketListener wire;
    static FogRenderer fog;
    static final Random rng = new Random(762032);
    static List<Holder<MobEffect>> focus;
    static int ALL;  // 128번째 줄부터 효과를 번호 차례로 하나씩 다 보낸 뒤의 줄 (26.3 은 40개라 208)
    static void tables(Path dest) throws Exception {
        focus = List.of(MobEffects.NIGHT_VISION, MobEffects.DARKNESS, MobEffects.BLINDNESS,
        MobEffects.CONDUIT_POWER, MobEffects.NAUSEA, MobEffects.INVISIBILITY, MobEffects.FIRE_RESISTANCE);
        var reg = BuiltInRegistries.MOB_EFFECT;
        try (var file = Files.newBufferedWriter(dest)) {
            for (var e : reg) file.write(reg.getId(e)+"\t"+reg.getKey(e)+"\t"+focus.indexOf(reg.wrapAsHolder(e))+"\t"+
                e.getBlendInDurationTicks()+"\t"+e.getBlendOutDurationTicks()+"\t"+e.getBlendOutAdvanceTicks()+"\n");
        }
        // 고정된 색과 거리를 바닐라에서 뽑는다. 관전 거리는 시야 한 칸당 배율이다.
        try (var file = Files.newBufferedWriter(dest.resolveSibling("sight_fog.tsv"))) {
            var lava = new LavaFogEnvironment();
            var snow = new PowderedSnowFogEnvironment();
            for (FogEnvironment env : List.of(snow,lava,lava)) {
                var f = new FogData();
                var color = env.getBaseColor(w,lens,1,1);
                p.spectator = false;
                env.setupFog(f,lens,w,1,DeltaTracker.ONE);
                file.write(color.x()+"\t"+color.y()+"\t"+color.z()+"\t"+f.environmentalStart+"\t"+f.environmentalEnd+"\t");
                p.spectator = true;
                env.setupFog(f,lens,w,1,DeltaTracker.ONE);
                file.write(f.environmentalStart+"\t"+f.environmentalEnd+"\n");
                if (env==lava) p.forceAddEffect(new MobEffectInstance(MobEffects.FIRE_RESISTANCE,50),null);
            }
            p.removeEffectNoUpdate(MobEffects.FIRE_RESISTANCE);
            p.spectator = false;
        }
    }
    static void setup() throws Exception {
        Stubs.fill();
        mc = blank(Minecraft.class);
        set(Minecraft.class,"instance",mc);
        set(mc,"packetProcessor",new PacketProcessor(Thread.currentThread()));
        set(mc,"options",blank(Options.class));
        mc.options.setCameraType(CameraType.FIRST_PERSON);
        for (String s : List.of("cloudRange","gamma","hideLightningFlash","darknessEffectScale")) set(mc.options,s,blank(OptionInstance.class));
        set(mc,"gui",blank(Gui.class));
        set(mc.gui,"hud",blank(Hud.class));
        set(mc.gui.hud,"bossOverlay",bars=new BossHealthOverlay(mc));
        mc.level = w = blank(World.class);
        set(w,"minecraft",mc);
        set(w,"isClientSide",true);
        set(w,"tickRateManager",new TickRateManager());
        set(w,"endFlashState",new EndFlashState());
        w.light = blank(Light.class);
        set(w.light,"skyEngine",w.light.sky=new Layer<>());
        set(w.light,"blockEngine",w.light.block=new Layer<>());
        wire = blank(ClientPacketListener.class);
        set(wire,"level",w);
        set(wire,"minecraft",mc);
        p = blank(P.class);
        set(p,"activeEffects",new HashMap<>());
        set(p,"clientAvatarState",new net.minecraft.client.entity.ClientAvatarState());
        set(p,"level",w);
        set(p,"minecraft",mc);
        mc.player = p;
        lens = new Lens();
        set(lens,"entity",p);
        set(lens,"level",w);
        set(mc,"gameRenderer",game=blank(GameRenderer.class));
        set(game,"minecraft",mc);
        set(game,"mainCamera",lens);
        set(game,"lightmapRenderStateExtractor",lights=new LightmapRenderStateExtractor(game,mc));
        set(lights,"randomSource",RandomSource.create(0x5EED));
        fog = blank(FogRenderer.class);
    }
    static void timing() throws Exception {
        var r = new Random(766331);
        var rate = w.tickRateManager();
        var tickTarget = Minecraft.class.getDeclaredMethod("getTickTargetMillis",float.class);
        tickTarget.setAccessible(true);
        var timer = new DeltaTracker.Timer(20F,0L,ms -> {
            try { return (float)tickTarget.invoke(mc,ms); }
            catch (ReflectiveOperationException e) { throw new AssertionError(e); }
        });
        var entity = blank(Bolt.class);
        set(lens,"entity",entity);
        float[] rates = {0.125F,1F,1.1121F,3.663F,10F,17.2F,19.99F,20F,40F,10000F};
        long time = 0;
        for (int i=0; i<2048; ++i) {
            time += i%53==0 ? 2753 : r.nextInt(128);
            boolean advance = r.nextInt(19)!=0;
            int n = advance ? Math.min(10,timer.advanceGameTime(time)) : 0;
            float speed = i%13!=0 ? 0 : r.nextBoolean() ? rates[r.nextInt(rates.length)] : r.nextFloat()*24;
            boolean freeze = r.nextBoolean();
            int steps = r.nextInt(11)==0 ? r.nextInt(10) : -1;
            if (speed>0) wire.handleTickingState(new ClientboundTickingStatePacket(speed,freeze));
            if (steps>=0) wire.handleTickingStep(new ClientboundTickingStepPacket(steps));
            int mask = 0;
            for (int j=0;j<n;j++) { rate.tick(); if(rate.runsNormally()) mask |= 1<<j; }
            long ui = time + r.nextInt(8);
            timer.advanceRealTime(ui);
            line(time,ui,advance,speed,freeze,steps,n,mask,rate.runsNormally(),timer.getGameTimeDeltaPartialTick(!rate.isEntityFrozen(p)),
                timer.getGameTimeDeltaPartialTick(!rate.isEntityFrozen(entity)),timer.getGameTimeDeltaPartialTick(false),
                timer.getGameTimeDeltaTicks(),timer.getRealtimeDeltaTicks(),lens.getCameraEntityPartialTicks(timer));
            timer.updateFrozenState(!rate.runsNormally());
        }
        set(lens,"entity",p);
        set(w,"tickRateManager",new TickRateManager());
    }

    static class EndPhase extends RuntimeException { EndPhase() { super(null,null,false,false); } }
    static final EndPhase done = new EndPhase();
    static class Q extends P {
        boolean asleep;
        float n;
        int ice;
        public boolean isSleeping() { return asleep; }
        public boolean isSwimming() { return true; }
        public boolean isSprinting() { return false; }
        public boolean isFallFlying() { return false; }
        public int getTicksFrozen() { return ice; }
        public float getEffectBlendFactor(Holder<MobEffect> e,float t) { return n; }
        // 수면 카운터와 수중 적응을 갱신하고 물리 계산으로 넘어가기 전에 멈춘다.
        protected boolean updateIsUnderwater() { throw done; }
        public net.minecraft.world.entity.PlayerRideableJumping jumpableVehicle() { throw done; }
    }
    static class Ear extends net.minecraft.client.sounds.SoundManager {
        Ear() { super(null); }
        float pitch;
        public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance s) {
            try {
                if (!s.getIdentifier().equals(net.minecraft.sounds.SoundEvents.PORTAL_TRIGGER.location()) || (float)get(s,"volume") != .25f ||
                    !s.isRelative() || s.getSource()!=net.minecraft.sounds.SoundSource.AMBIENT) throw new AssertionError();
                pitch=(float)get(s,"pitch");
            } catch(Exception e) { throw new AssertionError(e); }
            return net.minecraft.client.sounds.SoundEngine.PlayResult.NOT_STARTED;
        }
    }
    static void playerOracle(DimensionType... dims) throws Exception {
        var q = blank(Q.class);
        set(wire,"clientLoaded",true);
        set(q,"connection",wire);
        set(q,"dropSpamThrottler",new net.minecraft.util.TickThrottler(20,1280));
        set(q,"clientAvatarState",new net.minecraft.client.entity.ClientAvatarState());
        set(q,"position",Vec3.ZERO);
        set(q,"mainSupportingBlockPos",Optional.empty());
        set(q,"fluidInteraction",new net.minecraft.world.entity.EntityFluidInteraction());  // 어느 유체에도 들지 않음 (26.3 의 wasTouchingWater=false)
        set(q,"deltaMovement",Vec3.ZERO);
        set(q,"level",w);
        var ear = blank(Ear.class);
        set(mc,"soundManager",ear);
        set(mc,"tutorial",blank(net.minecraft.client.tutorial.Tutorial.class));
        set(q,"minecraft",mc);
        set(q,"abilities",new net.minecraft.world.entity.player.Abilities());
        q.input = new net.minecraft.client.player.ClientInput();
        set(q,"random",RandomSource.create(404));
        var portal = (net.minecraft.world.level.block.Portal)net.minecraft.world.level.block.Blocks.NETHER_PORTAL;
        q.setPortalCooldown(5);
        var loading = blank(net.minecraft.client.gui.screens.LevelLoadingScreen.class);
        var r = new Random(412);
        for (int i=0;i<1024;i++) {
            boolean inside=i%177<95, pause=i%121<6;
            q.wet=i<610 || i>=680 && i%111<84;
            q.spectator=i>680 && r.nextBoolean();
            q.asleep=i%210<124;
            q.ice=r.nextInt(220);
            q.n=i%110<38 ? 0 : r.nextFloat();
            float t=r.nextFloat();
            ear.pitch=0;
            if (inside) q.setAsInsidePortal(portal,BlockPos.ZERO);
            set(mc.gui,"screen",pause?loading:null);
            try { q.tick(); throw new AssertionError(); } catch(EndPhase stop) {}
            q.noPhysics=true;
            try { q.aiStep(); throw new AssertionError(); } catch(EndPhase stop) {}
            var dim=dims[i%dims.length];
            int sky=r.nextInt(16), block=r.nextInt(16), dark=r.nextInt(16);
            w.light.sky.value=sky;
            w.light.block.value=block;
            set(w,"skyDarken",dark);
            put(q.wet,q.spectator,q.asleep,inside,pause,q.ice,sky,block,dark,dim.ambientLight(),q.n,t);
            line(q.oPortalEffectIntensity,q.portalEffectIntensity,Mth.lerp(t,q.oPortalEffectIntensity,q.portalEffectIntensity),
                q.getSpinningEffectAngle(t),q.getWaterVision(),q.getPercentFrozen(),Lightmap.getBrightness(dim,w.getMaxLocalRawBrightness(BlockPos.ZERO)),
                ear.pitch,q.getSleepTimer(),get(q,"waterVisionTime"),get(q,"spinningEffectTime"),get(q,"spinningEffectSpeed"),q.getPortalCooldown(),ear.pitch!=0);
        }
    }

    static class Bolt extends net.minecraft.world.entity.LightningBolt {
        Bolt() { super(null,null); }
        boolean gone;
        public boolean isSilent() { return false; }
        public int countPlayerPassengers() { return 0; }
        public void baseTick() {}
        public void remove(RemovalReason reason) { gone = true; }
    }
    static Bolt bolt;
    static int water;
    static Vector3fc oldSky = new Vector3f();
    static final Vector3fc flash = new Vector3f(.8f,.8f,1f);
    static Method flashColor, flashFactor;
    static final Set<Integer> bosses = new HashSet<>();

    static void packets(int i) throws Exception {
        var registry = BuiltInRegistries.MOB_EFFECT;
        // 강제 갱신, 만료 후 제거 지연, 잘못된 대상, 시각 효과 이외의 모든 번호도 포함한다.
        int id = i<128 ? -1 : i<ALL ? (i-128)/2 : i%3==0 ? registry.getId(focus.get(rng.nextInt(focus.size())).value()) : -1;
        put(id);
        if (id>=0) {
            int who = i>ALL && rng.nextInt(11)==0 ? 47 : 19;
            int flags = i<ALL ? i%2==0 ? i&15 : -1 : rng.nextInt(3)==0 ? -1 : rng.nextInt(16);
            int duration = switch(rng.nextInt(7)) {
                case 0 -> -1; case 1 -> 0; case 2 -> 201; case 3 -> 22; case 4 -> 63; default -> rng.nextInt(320);
            };
            int amplifier = rng.nextInt(256);
            put(who,flags,amplifier,duration);
            var type = registry.wrapAsHolder(registry.byId(id));
            if (flags<0) wire.handleRemoveMobEffect(new ClientboundRemoveMobEffectPacket(who,type));
            else {
                var e = new MobEffectInstance(type,duration,amplifier,(flags&1)!=0,(flags&2)!=0,(flags&4)!=0);
                wire.handleUpdateMobEffect(new ClientboundUpdateMobEffectPacket(who,e,(flags&8)!=0));
            }
        }
        int bar = i<ALL || i%11!=0 ? -1 : rng.nextInt(3);
        put(bar);
        if (bar>=0) {
            int flags = rng.nextInt(8);
            int op = bosses.contains(bar) ? rng.nextBoolean() ? 1 : 5 : 0;
            put(op,flags);
            UUID uuid = new UUID(0,bar);
            var event = new LerpingBossEvent(uuid,Component.empty(),1,BossEvent.BossBarColor.PINK,
                BossEvent.BossBarOverlay.PROGRESS,(flags&1)!=0,false,(flags&4)!=0);
            if (op==1) { bars.update(ClientboundBossEventPacket.createRemovePacket(uuid)); bosses.remove(bar); }
            else if (op==0) { bars.update(ClientboundBossEventPacket.createAddPacket(event)); bosses.add(bar); }
            else bars.update(ClientboundBossEventPacket.createUpdatePropertiesPacket(event));
        }
        int seed = i>=ALL && i%61==0 ? 1+rng.nextInt(1000000) : 0;
        put(seed);
        if (seed!=0) {
            bolt = blank(Bolt.class);
            set(bolt,"level",w);
            set(bolt,"position",Vec3.ZERO);
            var random = RandomSource.create(seed);
            set(bolt,"random",random);
            set(bolt,"life",2);
            random.nextLong();
            set(bolt,"flashes",random.nextInt(3)+1);
        }
    }

    static Vector3f color() { return new Vector3f(rng.nextFloat(),rng.nextFloat(),rng.nextFloat()); }
    static void mixes(List<? extends Holder<Biome>> biomes) throws Exception {
        // 26.3의 번개 환경 레이어를 직접 호출하고 나머지 속성은 카메라 입력으로 준다.
        for (var m : ClientLevel.class.getDeclaredMethods()) if (m.getName().startsWith("lambda$addEnvironmentAttributeLayers$")) {
            m.setAccessible(true);
            if (m.getParameterCount()==3) flashColor=m;
            else if (m.getParameterCount()==2) flashFactor=m;
        }
        var spin = LocalPlayer.class.getDeclaredMethod("tickSpinningEffect");
        spin.setAccessible(true);
        var team = new net.minecraft.world.scores.PlayerTeam(new net.minecraft.world.scores.Scoreboard(),"one");
        var flat = new ClientLevel.ClientLevelData(Difficulty.NORMAL,false,true);
        var normal = new ClientLevel.ClientLevelData(Difficulty.NORMAL,false,false);
        var types = new FogType[]{FogType.NONE,FogType.WATER,FogType.LAVA,FogType.POWDER_SNOW};
        var end = w.endFlashState();
        var camera = new net.minecraft.client.renderer.state.level.CameraRenderState();
        var other = blank(Bolt.class);
        var light = new LightmapRenderState();
        float lastFactor = 1;
        var registry = BuiltInRegistries.MOB_EFFECT;
        for (int i=0; i<4096; ++i) {
            packets(i);
            boolean frozen = i>ALL && i%41<7;
            w.tickRateManager().setFrozen(frozen);
            w.tickRateManager().tick();
            mc.player = null; // 손의 아이템 연출만 생략한다.
            game.tick();
            mc.player = p;
            for (var e : p.getActiveEffects()) e.tickClient();
            spin.invoke(p);
            if (!frozen && bolt!=null && !bolt.gone) bolt.tick();
            int counter = (int)get(w,"skyFlashTime");
            if (counter>0) w.setSkyFlashTime(counter-1);
            int clock = i<ALL ? i : rng.nextInt(4000000);
            end.tick(clock);
            int fluid = i<128 ? 0 : i%2==1 ? 0 : 1+rng.nextInt(3);
            lens.fluid = types[fluid];
            boolean slab = rng.nextBoolean();
            set(w,"clientLevelData",slab ? flat : normal);
            int chunks = 2+rng.nextInt(64), clouds = 3+rng.nextInt(77);
            set(mc.options.cloudRange(),"value",clouds);
            w.min = (rng.nextInt(26)-20)*16;
            w.light.sky.value = rng.nextInt(16);
            w.biome = biomes.get(rng.nextInt(biomes.size()));
            float y = w.min+(slab && rng.nextBoolean() ? rng.nextFloat() : rng.nextFloat()*118-4);
            lens.pos = new Vec3(0,y,0);
            lens.look.set(rng.nextFloat()*2-1,0,0);
            p.spectator = rng.nextInt(6)==0;
            p.invisible = rng.nextBoolean();
            p.team = rng.nextBoolean() ? team : null;
            p.wet = i>=ALL && (fluid==1 || i%360<110);
            water = p.wet ? Math.min(600,water+(p.spectator?10:1)) : Math.max(0,water-10);
            set(p,"waterVisionTime",water);
            put(frozen,clock,fluid,slab,chunks,clouds,w.min,w.light.sky.value,w.biome.value().hasPrecipitation(),y,lens.look.x,
                p.spectator,p.invisible,p.team!=null,p.wet);
            float t = i%16==0 ? 1 : i%17==0 ? 0 : rng.nextFloat();
            float delta = rng.nextFloat()*1.5f;
            w.rain = i%3==0 ? 0 : rng.nextFloat();
            w.thunder = w.rain*rng.nextFloat();
            float sun = rng.nextFloat()*360;
            var base = color();
            if (i%29==0) base.y=0;
            var glow = new Vector4f(color(),rng.nextFloat());
            float start = rng.nextFloat()*200-32, finish = rng.nextFloat()*640, skyEnd = rng.nextFloat()*1050, cloudEnd = rng.nextFloat()*1150;
            var sky = color();
            boolean hide = i%113<20;
            set(mc.options.hideLightningFlash(),"value",hide);
            float skyFactor = rng.nextFloat(), flicker = (float)get(lights,"blockLightFlicker");
            float gamma = rng.nextFloat(), strength = i%8==0 ? 0 : rng.nextFloat();
            set(mc.options.gamma(),"value",(double)gamma);
            set(mc.options.darknessEffectScale(),"value",(double)strength);
            p.tickCount = rng.nextInt(9000000);
            var blockTint = color(); var skyLight = color(); var ambient = color(); var night = color();
            put(t,delta,w.rain,w.thunder,sun,base,glow,start,finish,skyEnd,cloudEnd,sky,hide,
                skyFactor,flicker,gamma,strength,p.tickCount,blockTint,skyLight,ambient,night);
            var attr = lens.probe.values;
            var current = (Vector3fc)flashColor.invoke(w,flash,sky,i);
            var visible = SKY_COLOR.type().partialTickLerp().apply(t,oldSky,current);
            oldSky = current;
            attr.put(SKY_COLOR,visible);
            attr.put(SUN_ANGLE,sun);
            attr.put(SUNRISE_SUNSET_COLOR,glow);
            attr.put(fluid==1?WATER_FOG_COLOR:FOG_COLOR,base);
            attr.put(fluid==1?WATER_FOG_START_DISTANCE:FOG_START_DISTANCE,start);
            attr.put(fluid==1?WATER_FOG_END_DISTANCE:FOG_END_DISTANCE,finish);
            attr.put(SKY_FOG_END_DISTANCE,skyEnd);
            attr.put(CLOUD_FOG_END_DISTANCE,cloudEnd);
            attr.put(SKY_LIGHT_FACTOR,flashFactor.invoke(w,skyFactor,i));
            attr.put(BLOCK_LIGHT_TINT,blockTint);
            attr.put(SKY_LIGHT_COLOR,skyLight);
            attr.put(AMBIENT_LIGHT_COLOR,ambient);
            attr.put(NIGHT_VISION_COLOR,night);
            put(p.getActiveEffects().size());
            for (var e : p.getActiveEffects()) put(registry.getId(e.getEffect().value()),e.getDuration(),e.getAmplifier(),
                e.isAmbient(),e.isVisible(),e.showIcon(),e.getBlendFactor(p,0),e.getBlendFactor(p,1),e.getBlendFactor(p,t));
            put(p.getWaterVision(),p.hasEffect(MobEffects.NIGHT_VISION)?GameRenderer.nightVisionScale(p,t):0f,
                p.getEffectBlendFactor(MobEffects.NAUSEA,t),p.getSpinningEffectAngle(t),p.isInvisibleTo(p),bars.shouldCreateWorldFog(),
                game.bossOverlayWorldDarkening(t),end.getXAngle(),end.getYAngle(),end.getIntensity(t),(int)get(w,"skyFlashTime")>0,visible);
            var f = fog.setupFog(lens,chunks,new Delta(t,delta),game.bossOverlayWorldDarkening(t),w,bars.shouldCreateWorldFog());
            put(f.color,f.environmentalStart,f.environmentalEnd,f.renderDistanceStart,f.renderDistanceEnd,f.skyEnd,f.cloudEnd);
            lens.extractRenderState(camera,new Delta(t,delta));
            put(!bars.shouldCreateWorldFog() && !camera.entityRenderState.doesMobEffectBlockSky && lens.fluid!=FogType.LAVA && lens.fluid!=FogType.POWDER_SNOW);
            lights.extract(light,1);
            if (!light.needsUpdate) throw new AssertionError();
            put(light.skyFactor,light.blockFactor,light.nightVisionEffectIntensity,light.darknessEffectScale,light.bossOverlayWorldDarkening,
                light.brightness,light.blockLightTint,light.skyLightColor,light.ambientColor,light.nightVisionColor);
            float factor = (float)attr.get(SKY_LIGHT_FACTOR);
            attr.put(SKY_LIGHT_FACTOR,SKY_LIGHT_FACTOR.type().partialTickLerp().apply(1,lastFactor,factor));
            set(lights,"needsUpdate",true);
            lights.extract(light,1);
            line(light.skyFactor);
            lastFactor = factor;
            // 관전 중인 카메라에는 내 효과와 수중 적응을 적용하지 않는다.
            if (i%8==0) {
                set(lens,"entity",other);
                var remote = fog.setupFog(lens,chunks,new Delta(t,delta),game.bossOverlayWorldDarkening(t),w,bars.shouldCreateWorldFog());
                line(remote.color,remote.environmentalStart,remote.environmentalEnd,remote.renderDistanceStart,remote.renderDistanceEnd,
                    remote.skyEnd,remote.cloudEnd,!bars.shouldCreateWorldFog() && lens.fluid!=FogType.LAVA && lens.fluid!=FogType.POWDER_SNOW);
                set(lens,"entity",p);
            }
        }
    }

    static void removal() throws Exception {
        p.getActiveEffectsMap().clear();
        wire.handleUpdateMobEffect(new ClientboundUpdateMobEffectPacket(19,new MobEffectInstance(MobEffects.DARKNESS,160),true));
        var effect = p.getEffect(MobEffects.DARKNESS);
        for (int i=0; i<32; ++i) {
            boolean loaded = i>=4, removed = i>=17;
            if (removed) set(p,"removalReason",Entity.RemovalReason.KILLED);
            if (loaded && i<=17) effect.tickClient();
            float t = rng.nextFloat();
            line(loaded,removed,t,effect.getDuration(),p.getEffectBlendFactor(MobEffects.DARKNESS,t));
        }
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var lookup = net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        var dims = lookup.lookupOrThrow(Registries.DIMENSION_TYPE);
        ALL = 128 + 2 * BuiltInRegistries.MOB_EFFECT.size();
        setup();
        tables(Path.of(args[0]));
        Path dest = Path.of(args[1]);
        Files.createDirectories(dest.getParent());
        try (PrintWriter file = new PrintWriter(Files.newBufferedWriter(dest))) {
            out = file;
            timing();
            mixes(lookup.lookupOrThrow(Registries.BIOME).listElements().sorted(Comparator.comparing(b -> b.key().identifier())).toList());  // 해시 차례라 실행마다 달랐다
            removal();
            playerOracle(dims.getOrThrow(BuiltinDimensionTypes.OVERWORLD).value(),dims.getOrThrow(BuiltinDimensionTypes.NETHER).value());
            if (out.checkError()) throw new IOException();
        }
    }
}
