import java.io.*;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.file.*;
import java.util.*;
import java.util.function.Predicate;
import com.mojang.authlib.GameProfile;
import io.netty.buffer.Unpooled;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.gui.Gui;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.multiplayer.prediction.BlockStatePredictionHandler;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.resources.sounds.SoundInstance;
import net.minecraft.client.sounds.*;
import net.minecraft.client.tutorial.Tutorial;
import net.minecraft.core.*;
import net.minecraft.core.component.*;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.network.*;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.game.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.sounds.*;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.HashOps;
import net.minecraft.util.RandomSource;
import net.minecraft.world.*;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.damagesource.DamageSources;
import net.minecraft.world.effect.*;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.ai.attributes.Attributes;
import net.minecraft.world.entity.player.Input;
import net.minecraft.world.flag.*;
import net.minecraft.world.inventory.*;
import net.minecraft.world.item.*;
import net.minecraft.world.item.Items;
import net.minecraft.world.item.context.BlockPlaceContext;
import net.minecraft.world.item.crafting.*;
import net.minecraft.world.level.*;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.border.WorldBorder;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.phys.*;
import net.minecraft.world.phys.shapes.*;

// dev/tools/oracle.sh Interaction build/interaction
public class Interaction {
    static Minecraft mc;
    static Wire wire;
    static World world;
    static Player player;
    static RegistryAccess.Frozen access;
    static HolderLookup.Provider lookup;
    static final Map<Object,Integer> ids = new HashMap<>();
    static <T> T empty(Class<T> type) throws Exception {
        var u = Class.forName("sun.misc.Unsafe");
        var field = u.getDeclaredField("theUnsafe");
        field.setAccessible(true);
        return type.cast(u.getMethod("allocateInstance", Class.class).invoke(field.get(null), type));
    }
    static Field field(Class<?> type, String name) throws Exception {
        Field f = type.getDeclaredField(name);
        f.setAccessible(true);
        return f;
    }
    static void set(Class<?> type, Object target, String name, Object value) throws Exception {
        field(type, name).set(target, value);
    }
    static Method method(Class<?> type, String name) throws Exception {
        Method m = type.getDeclaredMethod(name);
        m.setAccessible(true);
        return m;
    }
    @SuppressWarnings("unchecked")
    static byte[] encode(Packet<?> p) throws Exception {
        var b = new RegistryFriendlyByteBuf(Unpooled.buffer(), access);
        try {
            b.writeVarInt(ids.get(p.type()));
            var codec = (StreamCodec<RegistryFriendlyByteBuf,Object>)p.getClass().getField("STREAM_CODEC").get(null);
            codec.encode(b, p);
            return io.netty.buffer.ByteBufUtil.getBytes(b);
        } finally { b.release(); }
    }
    static class Harness extends Minecraft {
        Harness() { super(null); }
        boolean ctrl;
        @Override public boolean hasControlDown() { return ctrl; }
    }
    static class Quiet extends SoundManager {
        Quiet() { super(null); }
        @Override public SoundEngine.PlayResult play(SoundInstance s) { return SoundEngine.PlayResult.NOT_STARTED; }
    }
    static class Wire extends ClientPacketListener {
        List<Packet<?>> packets;
        Wire() { super(null, null, null); }
        @Override public GameProfile getLocalGameProfile() { return new GameProfile(new UUID(0, 42), "interaction"); }
        @Override public void send(Packet<?> p) { packets.add(p); }
        @Override public FeatureFlagSet enabledFeatures() { return FeatureFlags.VANILLA_SET; }
        @Override public HashedPatchMap.HashGenerator decoratedHashOpsGenenerator() {
            var ops = access.createSerializationContext(HashOps.CRC32C_INSTANCE);
            return c -> c.encodeValue(ops).getOrThrow().asInt();
        }
    }
    static class World extends ClientLevel {
        Map<Long,BlockState> blocks;
        Entity target;
        BlockStatePredictionHandler prediction;
        World() { super(null, null, null, null, 0, 0, null, 0); }
        @Override public boolean isClientSide() { return true; }
        @Override public int getMinY() { return -64; }
        @Override public int getHeight() { return 384; }
        @Override public long getGameTime() { return 0; }
        @Override public boolean hasChunk(int x,int z) { return true; }
        @Override public BlockGetter getChunkForCollisions(int x,int z) { return this; }
        @Override public FeatureFlagSet enabledFeatures() { return FeatureFlags.VANILLA_SET; }
        @Override public BlockState getBlockState(BlockPos p) { return blocks.getOrDefault(p.asLong(), Blocks.AIR.defaultBlockState()); }
        @Override public FluidState getFluidState(BlockPos p) { return getBlockState(p).getFluidState(); }
        @Override public BlockEntity getBlockEntity(BlockPos p) { return null; }
        @Override public RecipeAccess recipeAccess() { return Menus.recipes; }
        @Override public <T extends Entity> List<T> getEntities(net.minecraft.world.level.entity.EntityTypeTest<Entity,T> type,
                                                                 AABB area, Predicate<? super T> test) {
            List<T> result = new ArrayList<>();
            for (var e : getEntities((Entity)null,area,t->true)) {
                T match=type.tryCast(e);
                if (match!=null && test.test(match)) result.add(match);
            }
            return result;
        }
        @Override public List<Entity> getEntities(Entity e,AABB area,Predicate<? super Entity> test) {
            var result = new ArrayList<Entity>();
            if (target != null && e != target && area.intersects(target.getBoundingBox()) && test.test(target)) result.add(target);
            if (player != null && e != player && area.intersects(player.getBoundingBox()) && test.test(player)) result.add(player);
            return result;
        }
        // 청크 대신 작은 배치에 쓰되 예측과 복구는 실제 처리기를 거친다.
        @Override public boolean setBlock(BlockPos p,BlockState s,int flags,int limit) {
            var old = getBlockState(p);
            if (s == old || isOutsideBuildHeight(p)) return false;
            if (prediction.isPredicting()) prediction.retainKnownServerState(p, old, player);
            if (s.isAir()) blocks.remove(p.asLong()); else blocks.put(p.asLong(),s);
            return true;
        }
        @Override public void destroyBlockProgress(int id,BlockPos p,int stage) {}
        @Override public void addBreakingBlockEffects(BlockPos p,Direction d,boolean sound) {}
        @Override public void addParticle(net.minecraft.core.particles.ParticleOptions p,double x,double y,double z,double a,double b,double c) {}
        @Override public void levelEvent(Entity source,int event,BlockPos p,int data) {}
        @Override public void playLocalSound(double x,double y,double z,SoundEvent s,SoundSource src,float v,float pitch,boolean delay) {}
        @Override public void playSeededSound(Entity e,double x,double y,double z,Holder<SoundEvent> s,SoundSource src,float v,float pitch,long seed) {}
    }
    static class Player extends LocalPlayer {
        boolean sneak, submerged;
        Player(int id) {
            super(mc, world, wire, null, null, Input.EMPTY, false, null, null);
            setId(id);
        }
        @Override public GameType gameMode() { return getId()==2 ? GameType.SURVIVAL : mc.gameMode.getPlayerMode(); }
        @Override public boolean isShiftKeyDown() { return sneak; }
        @Override public boolean isEyeInFluid(net.minecraft.tags.TagKey<net.minecraft.world.level.material.Fluid> tag) {
            return submerged && tag == net.minecraft.tags.FluidTags.WATER;
        }
        @Override public void updateTutorialInventoryAction(ItemStack a,ItemStack b,ClickAction c) {}
        @Override public void handleCreativeModeItemDrop(ItemStack s) {}
        @Override public boolean canDropItems() { return true; }
        @Override public void itemUsed(InteractionHand hand) {}
        @Override public void openItemGui(ItemStack stack,InteractionHand hand) {}
        @Override public void awardStat(net.minecraft.stats.Stat<?> stat,int value) {}
    }
    static void setup() throws Exception {
        setup(World.class);
    }
    static void setup(Class<? extends World> worldClass) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        lookup = VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(DataComponentInitializers.PendingComponents::apply);
        access = RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY);
        var packs = ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        try (var resources = new MultiPackResourceManager(PackType.SERVER_DATA, packs.openAllSelected())) {
            TagLoader.loadTagsForExistingRegistries(resources, access).forEach(tags -> tags.apply());
        }
        GameProtocols.SERVERBOUND_TEMPLATE.details().listPackets(ids::put);
        Stubs.fill();
        mc = empty(Harness.class);
        set(Minecraft.class,null,"instance",mc);
        set(Minecraft.class,mc,"options",empty(Options.class));
        set(Minecraft.class,mc,"gui",empty(Gui.class));
        set(Gui.class,mc.gui,"minecraft",mc);
        set(Minecraft.class,mc,"mouseHandler",empty(MouseHandler.class));
        set(MouseHandler.class,mc.mouseHandler,"mouseGrabbed",true);
        set(Minecraft.class,mc,"tutorial",new Tutorial(mc,mc.options));
        set(Minecraft.class,mc,"soundManager",empty(Quiet.class));
        for (Field f : Options.class.getDeclaredFields()) if (f.getType()==KeyMapping.class && !java.lang.reflect.Modifier.isStatic(f.getModifiers()))
            set(Options.class,mc.options,f.getName(),empty(KeyMapping.class));
        var keys = new KeyMapping[9];
        for (int i=0;i<9;i++) keys[i]=empty(KeyMapping.class);
        set(Options.class,mc.options,"keyHotbarSlots",keys);
        wire = empty(Wire.class);
        wire.packets = new ArrayList<>();
        mc.gameMode = new MultiPlayerGameMode(mc,wire);
        Menus.setup();
        world = empty(worldClass);
        var levelData = new ClientLevel.ClientLevelData(Difficulty.NORMAL,false,false);
        set(Level.class,world,"levelData",levelData);
        set(ClientLevel.class,world,"clientLevelData",levelData);
        set(ClientPacketListener.class,wire,"scoreboard",new net.minecraft.world.scores.Scoreboard());
        world.blocks = new HashMap<>();
        set(Level.class,world,"registryAccess",access);
        set(Level.class,world,"random",RandomSource.create(42));
        set(Level.class,world,"soundSeedGenerator",world.getRandom());
        var damage = variantRegistry(lookup.lookupOrThrow(net.minecraft.core.registries.Registries.DAMAGE_TYPE));
        set(Level.class,world,"damageSources",new DamageSources(new RegistryAccess.ImmutableRegistryAccess(List.of(damage))));
        set(ClientLevel.class,world,"minecraft",mc);
        set(ClientLevel.class,world,"connection",wire);
        set(ClientLevel.class,world,"tickRateManager",new TickRateManager());
        set(ClientLevel.class,world,"worldBorder",new WorldBorder());
        set(ClientLevel.class,world,"environmentAttributes",EnvironmentAttributeSystem.builder().build());
        set(ClientLevel.class,world,"blockStatePredictionHandler",world.prediction=new BlockStatePredictionHandler());
        mc.level = world;
        mc.player = player = new Player(1);
        player.setPos(8.5, 4, 5.5);
        player.setYRot(0);  // 26.3 의 처음 방향은 언제나 0~6.28도(남쪽)였는데 26.4 는 0~360도 가운데 무작위다
        player.setOnGround(true);
    }

    @SuppressWarnings({"unchecked","rawtypes"})
    static <T> Registry<T> variantRegistry(HolderLookup.RegistryLookup<T> domain) {
        var r = new MappedRegistry<T>((net.minecraft.resources.ResourceKey)domain.key(),domain.registryLifecycle());
        domain.listElements().sorted(java.util.Comparator.comparing(h -> h.key().identifier().toString())).forEach(h -> Registry.register(r,h.key(),h.value()));  // 진짜 게임은 데이터팩의 파일 이름순이다
        return r.freeze();
    }
    static void shapeRows(StringBuilder out,String prefix,VoxelShape shape) {
        for (var b : shape.toAabbs())
            out.append(prefix+"\t"+b.minX+"\t"+b.minY+"\t"+b.minZ+"\t"+b.maxX+"\t"+b.maxY+"\t"+b.maxZ+"\n");
    }
    static String dimensions(Entity e) {
        var d = e.getDimensions(Pose.STANDING);
        return d.width()+"\t"+d.height()+"\t"+d.eyeHeight();
    }
    static final StringBuilder entityActions = new StringBuilder();
    static void shapes() throws Exception {
        var out = new StringBuilder();
        for (var s : Block.BLOCK_STATE_REGISTRY) {
            int id = Block.getId(s);
            shapeRows(out,"face\t"+id,s.getInteractionShape(EmptyBlockGetter.INSTANCE,BlockPos.ZERO));
            if (s.is(Blocks.SCAFFOLDING)) {
                var p = new BlockPos(0,player.getBlockY(),0);
                shapeRows(out,"low\t"+id,s.getCollisionShape(world,p,CollisionContext.of(player)));
            }
        }
        // 엔티티를 처음 만들 때 동물 변종과 그림 등의 기본값을 조회한다.
        List<Registry<?>> regs = new ArrayList<>();
        access.registries().forEach(r -> regs.add(r.value()));
        for (var r : lookup.listRegistries().toList()) {
            String key = r.key().identifier().getPath();
            if (key.endsWith("variant") || key.endsWith("archetype")) regs.add(variantRegistry(r));
        }
        set(Level.class,world,"registryAccess",new RegistryAccess.ImmutableRegistryAccess(regs).freeze());
        try {
            for (EntityType<?> t : BuiltInRegistries.ENTITY_TYPE) {
                int id = BuiltInRegistries.ENTITY_TYPE.getId(t);
                Entity e = t == EntityTypes.PLAYER ? player : t.create(world,new EntitySpawnRequest(EntitySpawnReason.LOAD,true));
                boolean projectile = e instanceof net.minecraft.world.entity.projectile.Projectile;
                out.append("entity\t"+id+"\t"+(e.isPickable()?1:0)+"\t"+e.getPickRadius()+"\t"+(projectile?1:0)
                    +"\t"+(e instanceof LivingEntity?1:0)+"\t"+dimensions(e)+"\n");
                out.append("obstacle\t"+id+"\t"+(e.blocksBuilding?1:0)+"\n");
                if (e.isPickable() && e!=player) {
                    entityActions.append("E\t"+id);
                    for (int i=0;i<4;i++) {
                        player.sneak=(i&2)!=0;
                        player.setItemInHand(main,(i&1)==0 ? ItemStack.EMPTY : new ItemStack(Items.STONE));
                        int result=0;
                        try { result=outcome(player.interactOn(e,main,Vec3.ZERO)); }
                        catch (RuntimeException ex) { throw new IllegalStateException("interact "+id,ex); }
                        entityActions.append("\t"+result);
                    }
                    entityActions.append("\n");
                    player.sneak=false;
                    player.setItemInHand(main,ItemStack.EMPTY);
                }
                if (e instanceof Mob mob) mob.setBaby(true);
                if (e instanceof net.minecraft.world.entity.decoration.ArmorStand) {
                    Method small = e.getClass().getDeclaredMethod("setSmall",boolean.class);
                    small.setAccessible(true);
                    small.invoke(e,true);
                }
                if (e instanceof LivingEntity living && living.isBaby()) out.append("baby\t"+id+"\t"+dimensions(e)+"\n");
            }
        } finally { set(Level.class,world,"registryAccess",access); }
        Files.writeString(Path.of("data/interaction_shapes.tsv"),out);
    }

    static int outcome(InteractionResult result) {
        if (result instanceof InteractionResult.Success s) return s.swingSource()==InteractionResult.SwingSource.PREDICTED ? 1 : 2;
        return result instanceof InteractionResult.Fail ? 3 : 0;
    }
    static final BlockPos at = new BlockPos(8,5,8);
    static final InteractionHand main = InteractionHand.MAIN_HAND;
    static BlockHitResult face(Direction d, boolean high) {
        var v = Vec3.atCenterOf(at).add(d.getStepX()*0.5, d.getStepY()*0.5, d.getStepZ()*0.5);
        if (d.getStepY()==0) v = v.add(0,high ? 0.25 : -0.25,0);
        return new BlockHitResult(v,d,at,false);
    }
    static void rules() throws Exception {
        var out = new StringBuilder(entityActions);
        Set<String> missing = new TreeSet<>();
        for (var s : Block.BLOCK_STATE_REGISTRY) {
            int id = Block.getId(s);
            String name = s.toString();
            String props = name.contains("[") ? name.substring(name.indexOf('[')+1,name.length()-1) : "-";
            world.blocks.clear();
            world.blocks.put(at.asLong(),s);
            int action = 0;
            try {
                var hit = face(Direction.UP,false);
                var a = s.useItemOn(ItemStack.EMPTY,world,player,main,hit);
                if (a instanceof InteractionResult.TryEmptyHandInteraction) a = s.useWithoutItem(world,player,hit);
                action = outcome(a);
            } catch (RuntimeException ex) { missing.add("click."+s.getBlock().getClass().getSimpleName()); }
            int after = Block.getId(world.getBlockState(at));
            out.append("S\t"+id+"\t"+Block.getId(s.getFluidState().createLegacyBlock())+"\t"+action+"\t"+after+"\t"+props+"\n");
        }
        for (Block b : BuiltInRegistries.BLOCK) {
            int id = BuiltInRegistries.BLOCK.getId(b);
            var stack = new ItemStack(b);
            if (b instanceof GameMasterBlock) out.append("B\t"+id+"\t1\n");
            if (stack.isEmpty()) continue;
            player.setItemInHand(main,stack);
            // 공기 중 평면에 놓은 경우의 여섯 면, 네 방위와 위아래 반쪽
            for (Direction d : Direction.values()) for (int rot=0;rot<4;rot++) for (int high=0;high<2;high++) {
                world.blocks.clear();
                world.blocks.put(at.asLong(),Blocks.STONE.defaultBlockState());
                player.setYRot(90*rot);
                player.setXRot(0);
                var ctx = new BlockPlaceContext(player,main,stack,face(d,high!=0));
                try {
                    var placed = b.getStateForPlacement(ctx);
                    int state = placed == null ? -1 : Block.getId(placed);
                    if (state!=Block.getId(b.defaultBlockState()))
                        out.append("P\t"+id+"\t"+(d.get3DDataValue()*8+rot*2+high)+"\t"+state+"\n");
                } catch (RuntimeException ex) { missing.add("place."+b.getClass().getSimpleName()); }
            }
        }
        player.setYRot(0);
        world.blocks.clear();
        player.getFoodData().setFoodLevel(10);
        for (Item item : BuiltInRegistries.ITEM) {
            var stack = new ItemStack(item,2);
            if (stack.isEmpty()) continue;
            player.setItemInHand(main,stack);
            int duration = 0, use = 0, count = stack.getCount();
            try {
                duration = stack.getUseDuration(player);
                if (item.getClass().getMethod("use",Level.class,net.minecraft.world.entity.player.Player.class,InteractionHand.class).getDeclaringClass()!=Item.class)
                    use = outcome(stack.use(world,player,main));
            } catch (RuntimeException ex) { missing.add("item."+item.getClass().getSimpleName()); }
            out.append("I\t"+BuiltInRegistries.ITEM.getKey(item)+"\t"+duration+"\t"+use+"\t"+(count-stack.getCount())+"\t"+(player.isUsingItem()?1:0)+"\n");
            if (player.isUsingItem()) player.stopUsingItem();
            player.getCooldowns().removeCooldown(player.getCooldowns().getCooldownGroup(stack));
        }
        player.getFoodData().setFoodLevel(20);
        player.setItemInHand(main,ItemStack.EMPTY);
        world.blocks.clear();
        if (!missing.isEmpty()) throw new IllegalStateException("additional context required: "+missing);
        Files.writeString(Path.of("data/interaction_rules.tsv"),out);
    }
    static PrintWriter log;
    static String vector(Vec3 p) { return p.x+" "+p.y+" "+p.z; }
    static String hit(HitResult h) {
        String prefix = h.getType().ordinal()+" "+vector(h.getLocation())+" ";
        if (h instanceof EntityHitResult e) return prefix+e.getEntity().getId();
        var b = (BlockHitResult)h;
        return prefix+b.getBlockPos().asLong()+" "+b.getDirection().get3DDataValue()+" "+(b.isInside()?1:0)+" "+(b.isWorldBorderHit()?1:0);
    }
    static void put(BlockPos pos,BlockState state) {
        world.setBlock(pos,state,3);
        log.print("B "+pos.asLong()+" "+Block.getId(state)+"\n");
    }
    static void entity(double x,double z) {
        var other = new Player(2);
        other.setPos(x,4,z);
        world.target = other;
        log.print("E "+x+" "+z+"\n");
    }
    static void aim(float yaw, float pitch) {
        player.setYRot(yaw);
        player.setYHeadRot(yaw);
        player.setXRot(pitch);
    }
    static void ray(Vec3 from,Vec3 to) {
        for (int shape=0;shape<2;shape++) for (var fluid : ClipContext.Fluid.values()) {
            var ctx = new ClipContext(from,to,ClipContext.Block.values()[shape],fluid,CollisionContext.empty());
            log.print("R "+shape+" "+fluid.ordinal()+" "+vector(from)+" "+vector(to)+" "+hit(world.clip(ctx))+"\n");
        }
    }
    static void pick(Item item,float yaw,float pitch) {
        player.setItemInHand(main,new ItemStack(item));
        aim(yaw,pitch);
        log.print("P "+BuiltInRegistries.ITEM.getKey(item)+" "+player.getYRot()+" "+player.getXRot()+" "+hit(player.raycastHitResult(1,player))+"\n");
    }
    static void rays() {
        Random rnd = new Random(132049);
        // 같은 칸 안에서 시작하는 광선, 경계 및 유체가 있는 칸도 포함한다.
        var set = List.of(Blocks.STONE,Blocks.WATER,Blocks.LAVA,Blocks.OAK_SLAB,Blocks.OAK_STAIRS,
            Blocks.OAK_FENCE,Blocks.GLASS_PANE,Blocks.DANDELION,Blocks.SHORT_GRASS,Blocks.SNOW,Blocks.BELL,
            Blocks.OAK_DOOR,Blocks.CHEST,Blocks.SCAFFOLDING,Blocks.LADDER,Blocks.CACTUS,Blocks.SOUL_SAND);
        for (Block b : set) {
            put(at,b.defaultBlockState());
            for (int n=0;n<40;n++) {
                var from = new Vec3(8+rnd.nextDouble(),5+rnd.nextDouble(),4+rnd.nextDouble());
                var to = new Vec3(8+rnd.nextDouble(),5+rnd.nextDouble(),10+rnd.nextDouble());
                if (n<8) from = new Vec3(8.5,5.25,8.5);
                if (n>=32) { from = new Vec3(8.5,9,8.5); to = new Vec3(8.5,4,8.5); }
                ray(from,to);
            }
        }
        put(at,Blocks.AIR.defaultBlockState());
        for (int i=0;i<100;i++) {
            entity(7.8+rnd.nextDouble()*1.4,6.1+rnd.nextDouble()*4.5);
            if (i%3==0) put(at,Blocks.STONE.defaultBlockState());
            for (Item item : List.of(Items.AIR,Items.IRON_SPEAR)) pick(item,(float)(rnd.nextDouble()*12-6),i%2==0?0:3);
            put(at,Blocks.AIR.defaultBlockState());
        }
        // 외곽과 면이 다른 블록, 같은 시각에 여러 면을 만나는 모서리, 흐르는 유체.
        Vec3 c = Vec3.atCenterOf(at);
        List<BlockState> samples = new ArrayList<>();
        for (Block b : List.of(Blocks.STONE,Blocks.CAULDRON,Blocks.COMPOSTER,Blocks.HOPPER,Blocks.BAMBOO,
            Blocks.POINTED_DRIPSTONE,Blocks.TALL_GRASS,Blocks.POWDER_SNOW))
            samples.add(b.defaultBlockState());
        for (Block b : List.of(Blocks.WATER,Blocks.LAVA)) for (int i : new int[]{1,4,7,8,15})
            samples.add(b.defaultBlockState().setValue(LiquidBlock.LEVEL,i));
        for (var s : samples) {
            put(at,s);
            ray(c,c);
            ray(c.add(0,0,-1),c.add(0,0,-0.5));
            ray(c.add(-2,-2,-2),c.add(2,2,2));
            ray(c.add(2,2,2),c.add(-2,-2,-2));
            for (int i=0;i<16;i++) {
                double h = rnd.nextDouble()-0.5, x = rnd.nextDouble()-0.5;
                ray(c.add(x,2,h),c.add(-x,-2,-h));
                ray(c.add(x,h,-2),c.add(x,h,2));
            }
        }
        entity(14,14);
        for (Block b : List.of(Blocks.SCAFFOLDING,Blocks.LIGHT)) {
            put(at,b.defaultBlockState());
            for (int i=-6;i<=6;i+=2) {
                pick(Items.AIR,i,0);
                pick(b.asItem(),i,0);
            }
        }
        put(at,Blocks.AIR.defaultBlockState());
        for (double x : new double[]{8.5,8.81,8.9,8.94}) for (double z : new double[]{5.5,6.5,7.5,8.8,9.75,10.36}) {
            entity(x,z);
            pick(Items.AIR,0,0);
            pick(Items.IRON_SPEAR,0,0);
        }
        for (double block : new double[]{1,2.5,4.5,7}) for (double reach : new double[]{1,3,5,7}) {
            player.getAttribute(Attributes.BLOCK_INTERACTION_RANGE).setBaseValue(block);
            player.getAttribute(Attributes.ENTITY_INTERACTION_RANGE).setBaseValue(reach);
            log.print("L "+block+" "+reach+"\n");
            for (double z : new double[]{7.25,8.75,11.5}) {
                entity(8.5,z);
                for (Block b : List.of(Blocks.AIR,Blocks.STONE)) {
                    put(at,b.defaultBlockState());
                    pick(Items.AIR,0,0);
                    pick(Items.IRON_SPEAR,0,0);
                }
            }
        }
        world.target=null;
    }
    static <T> void tags(Registry<T> r) {
        var tags = r.getTags().toList();
        log.print("G "+r.key().identifier()+" "+tags.size());
        for (var tag : tags) {
            log.print(" "+tag.key().location()+" "+tag.size());
            for (var h : tag) log.print(" "+r.getId(h.value()));
        }
        log.print("\n");
    }
    static void transformers() {
        var key=net.minecraft.core.registries.Registries.BLOCK_TRANSFORMER;
        var values=lookup.lookupOrThrow(key).listElements().toList();
        var ops=lookup.createSerializationContext(net.minecraft.nbt.NbtOps.INSTANCE);
        var buf=new FriendlyByteBuf(Unpooled.buffer());
        try {
            buf.writeUtf(key.identifier().toString());
            buf.writeVarInt(values.size());
            for (var v : values) {
                buf.writeUtf(v.key().identifier().toString());
                buf.writeBoolean(true);
                buf.writeNbt(BlockTransformer.DIRECT_CODEC.encodeStart(ops,v.value()).getOrThrow());
            }
            log.print("D "+io.netty.buffer.ByteBufUtil.hexDump(buf)+"\n");
        } finally { buf.release(); }
    }
    static final int ATTACK=1, LEFT=2, USE=4, RIGHT=8, PICK=16, DROP=32, SWAP=64, SNEAK=128, CTRL=256;
    static final int WATER=1, AIRBORNE=2, EFFECTS=4, ADVENTURE=8, HUNGRY=16;
    static int frames;
    static void scene(int mode,Item item,Item off,int flags) throws Exception {
        world.blocks.clear();
        world.target=null;
        set(ClientLevel.class,world,"blockStatePredictionHandler",world.prediction=new BlockStatePredictionHandler());
        set(Minecraft.class,mc,"rightClickDelay",0);
        set(Minecraft.class,mc,"missTime",0);
        mc.gameMode = new MultiPlayerGameMode(mc,wire);
        mc.player = player = new Player(1);
        mc.gameMode.setLocalMode(GameType.byId(mode),null);
        player.setPos(8.5,4,5.5);
        player.setOnGround((flags&AIRBORNE)==0);
        player.submerged = (flags&WATER)!=0;
        player.getFoodData().setFoodLevel((flags&HUNGRY)!=0 ? 8 : 20);
        player.setItemInHand(main,new ItemStack(item,Math.min(8,new ItemStack(item).getMaxStackSize())));
        player.setItemInHand(InteractionHand.OFF_HAND,new ItemStack(off));
        player.getInventory().setItem(1,new ItemStack(Items.STONE,4));
        if ((flags&ADVENTURE)!=0) {
            var predicate = new AdventureModePredicate(List.of(net.minecraft.advancements.predicates.BlockPredicate.Builder.block()
                .of(BuiltInRegistries.BLOCK,Blocks.STONE).build()));
            player.getMainHandItem().set(DataComponents.CAN_BREAK,predicate);
            player.getMainHandItem().set(DataComponents.CAN_PLACE_ON,predicate);
        }
        if ((flags&EFFECTS)!=0) {
            player.getActiveEffectsMap().put(MobEffects.HASTE,new MobEffectInstance(MobEffects.HASTE,1000,2));
            player.getActiveEffectsMap().put(MobEffects.MINING_FATIGUE,new MobEffectInstance(MobEffects.MINING_FATIGUE,1000,1));
            player.getAttribute(Attributes.MINING_EFFICIENCY).setBaseValue(6);
            player.getAttribute(Attributes.BLOCK_BREAK_SPEED).setBaseValue(1.75);
            player.getAttribute(Attributes.SUBMERGED_MINING_SPEED).setBaseValue(0.6);
        }
        aim(0,0);
        log.print("N "+mode+" "+BuiltInRegistries.ITEM.getKey(item)+" "+player.getMainHandItem().getCount()+" "+BuiltInRegistries.ITEM.getKey(off)+" "+flags+"\n");
    }
    static void ack(int seq,BlockPos pos,Block state) {
        if (state!=null) world.setServerVerifiedBlockState(pos,state.defaultBlockState(),19);
        int before=Block.getId(world.getBlockState(pos));
        world.handleBlockChangedAck(seq);
        log.print("A "+seq+" "+pos.asLong()+" "+(state==null?-1:Block.getId(state.defaultBlockState()))+" "+before+" "+Block.getId(world.getBlockState(pos))+"\n");
    }
    static String snapshot() {
        var text = new StringBuilder();
        text.append(world.blocks.size());
        new TreeMap<>(world.blocks).forEach((pos,state)->text.append(" "+pos+" "+Block.getId(state)));
        return text.toString();
    }
    static void key(KeyMapping k,boolean pressed,boolean down) throws Exception {
        set(KeyMapping.class,k,"clickCount",pressed?1:0);
        k.setDown(down);
    }
    static void step(int flags,int slot,float yaw,float pitch) throws Exception {
        wire.packets.clear();
        aim(yaw,pitch);
        player.sneak=(flags&SNEAK)!=0;
        ((Harness)mc).ctrl=(flags&CTRL)!=0;
        var o=mc.options;
        key(o.keyAttack,(flags&ATTACK)!=0,(flags&LEFT)!=0);
        key(o.keyUse,(flags&USE)!=0,(flags&RIGHT)!=0);
        key(o.keyPickItem,(flags&PICK)!=0,false);
        key(o.keyDrop,(flags&DROP)!=0,false);
        key(o.keySwapOffhand,(flags&SWAP)!=0,false);
        if (slot>=0) key(o.keyHotbarSlots[slot],true,false);
        Field delay=field(Minecraft.class,"rightClickDelay"), miss=field(Minecraft.class,"missTime");
        if (delay.getInt(mc)>0) delay.setInt(mc,delay.getInt(mc)-1);
        mc.hitResult = player.raycastHitResult(1,player);
        // tick 전체는 창과 실제 연결이 필요하다. 그 안의 입력 및 사용 처리만 호출한다.
        method(MultiPlayerGameMode.class,"ensureHasSentCarriedItem").invoke(mc.gameMode);
        method(Minecraft.class,"handleKeybinds").invoke(mc);
        if (miss.getInt(mc)>0) miss.setInt(mc,miss.getInt(mc)-1);
        method(LivingEntity.class,"updatingUsingItem").invoke(player);
        player.getCooldowns().tick();
        var charge = field(LivingEntity.class,"attackStrengthTicker");
        charge.setInt(player,charge.getInt(player)+1);
        float progress = field(MultiPlayerGameMode.class,"destroyProgress").getFloat(mc.gameMode);
        float speed=player.isUsingItem()?(float)method(LocalPlayer.class,"itemUseSpeedMultiplier").invoke(player):1;
        boolean slow=(boolean)method(LocalPlayer.class,"isSlowDueToUsingItem").invoke(player);
        log.print("F "+flags+" "+slot+" "+yaw+" "+pitch+" "+hit(mc.hitResult)+" "+world.prediction.currentSequence()+" "+Float.floatToRawIntBits(progress)
            +" "+(mc.gameMode.isDestroying()?1:0)+" "+mc.gameMode.getDestroyStage()+" "+delay.getInt(mc)+" "+miss.getInt(mc)
            +" "+(player.isUsingItem()?player.getUsedItemHand().ordinal():-1)+" "+player.getUseItemRemainingTicks()
            +" "+player.getMainHandItem().getCount()+" "+player.getOffhandItem().getCount()
            +" "+BuiltInRegistries.ITEM.getKey(player.getMainHandItem().getItem())+" "+BuiltInRegistries.ITEM.getKey(player.getOffhandItem().getItem())
            +" "+Float.floatToRawIntBits(speed)+" "+(slow?1:0)+" "+snapshot()+" "+wire.packets.size());
        for (var p : wire.packets) log.print(" "+HexFormat.of().formatHex(encode(p)));
        log.print("\n");
        frames++;
    }
    static void step(int flags) throws Exception { step(flags,-1,0,0); }
    static void hold(int flags,int n) throws Exception { for (int i=0;i<n;i++) step(flags); }
    static void scripts() throws Exception {
        for (int flags : new int[]{0,WATER,AIRBORNE,WATER|AIRBORNE|EFFECTS}) {
            scene(0,Items.DIAMOND_PICKAXE,Items.AIR,flags);
            put(at,Blocks.STONE.defaultBlockState());
            step(ATTACK|LEFT); hold(LEFT,12); step(0);
            if (flags==0) { ack(2,at,Blocks.AIR); step(0); }
        }
        scene(0,Items.DIAMOND_PICKAXE,Items.AIR,0);
        put(at,Blocks.STONE.defaultBlockState());
        step(ATTACK|LEFT); step(LEFT,-1,0,16); step(LEFT,1,0,0); step(0); step(DROP|SWAP|PICK); step(CTRL|DROP|PICK);
        scene(0,Items.AIR,Items.AIR,0);
        step(ATTACK|LEFT); hold(LEFT,3); step(ATTACK|LEFT); hold(LEFT,8); step(0);
        for (int mode=0;mode<4;mode++) {
            scene(mode,Items.DIRT,Items.AIR,0);
            put(at,Blocks.STONE.defaultBlockState());
            step(USE|RIGHT); hold(RIGHT,8); step(0);
            if (mode<2) { ack(1,at.north(),null); step(0); }
            step(ATTACK|LEFT); hold(LEFT,6); step(0);
        }
        for (Item item : List.of(Items.STONE,Items.OAK_LOG,Items.OAK_SLAB,Items.OAK_STAIRS,Items.GLASS)) {
            scene(0,item,Items.AIR,0);
            put(at,Blocks.STONE.defaultBlockState());
            step(USE); step(0); ack(1,at.north(),Blocks.DIRT); step(0);
        }
        for (Item item : List.of(Items.APPLE,Items.SHIELD,Items.SPYGLASS,Items.SNOWBALL,Items.ENDER_PEARL,Items.BOW)) {
            scene(0,item,Items.AIR,HUNGRY);
            step(USE|RIGHT); hold(RIGHT,9); step(ATTACK); step(0);
        }
        scene(0,Items.AIR,Items.SHIELD,0);
        put(at,Blocks.STONE.defaultBlockState()); step(USE|RIGHT); step(RIGHT); step(0);
        scene(0,Items.STONE,Items.AIR,0);
        put(at,Blocks.CRAFTING_TABLE.defaultBlockState()); step(USE); step(USE|SNEAK);
        scene(1,Items.DIAMOND_SWORD,Items.AIR,0);
        put(at,Blocks.STONE.defaultBlockState()); step(ATTACK|LEFT); hold(LEFT,7); step(0);
        scene(2,Items.DIAMOND_PICKAXE,Items.AIR,ADVENTURE);
        put(at,Blocks.STONE.defaultBlockState()); step(ATTACK|LEFT); hold(LEFT,6); step(0);
        scene(2,Items.DIRT,Items.AIR,ADVENTURE);
        put(at,Blocks.STONE.defaultBlockState()); step(USE);
        scene(0,Items.AIR,Items.AIR,0);
        entity(8.5,7.5); step(PICK|USE); step(USE|SNEAK); step(ATTACK);
        scene(3,Items.AIR,Items.AIR,0);
        step(ATTACK);
        entity(8.5,7.5); step(ATTACK); step(USE);
        for (var item : List.of(Items.APPLE,Items.MILK_BUCKET)) {
            scene(0,item,Items.AIR,HUNGRY);
            step(USE|RIGHT);
            hold(RIGHT,32);
            var event=new ClientboundEntityEventPacket(player,net.minecraft.world.entity.EntityEvent.USE_ITEM_COMPLETE);
            log.print("V "+HexFormat.of().formatHex(encode(event))+"\n");
            player.handleEntityEvent(net.minecraft.world.entity.EntityEvent.USE_ITEM_COMPLETE);
            step(0);
        }
        scene(0,Items.IRON_SPEAR,Items.AIR,0);
        step(ATTACK); hold(0,16); step(ATTACK); step(ATTACK);
        step(USE|RIGHT); hold(RIGHT,3); step(0);
        scene(0,Items.STONE,Items.AIR,0);
        put(at,Blocks.STONE.defaultBlockState());
        step(USE); ack(0,at.north(),Blocks.DIRT); step(0); ack(1,at.north(),null); step(0);
        for (var item : List.of(Items.DIAMOND_AXE,Items.DIAMOND_SHOVEL,Items.DIAMOND_HOE)) {
            scene(0,item,Items.AIR,0);
            put(at,(item==Items.DIAMOND_AXE?Blocks.OAK_LOG:Blocks.DIRT).defaultBlockState());
            step(USE); step(0);
        }
        for (var item : List.of(Items.OAK_LOG,Items.OAK_STAIRS,Items.STONE_SLAB)) {
            scene(0,item,Items.AIR,0);
            put(at,Blocks.STONE.defaultBlockState()); step(USE,-1,0,8); step(0);
        }
        scene(0,Items.DIAMOND_PICKAXE,Items.AIR,0);
        put(at,Blocks.STONE.defaultBlockState()); put(at.below(),Blocks.STONE.defaultBlockState());
        step(ATTACK|LEFT); step(LEFT,-1,0,20); step(0);
        scene(0,Items.DIAMOND_PICKAXE,Items.AIR,0);
        put(at,Blocks.STONE.defaultBlockState()); step(ATTACK|LEFT); step(LEFT,-1,0,15); step(0);
        scene(0,Items.DIRT,Items.AIR,0);
        put(at,Blocks.OAK_TRAPDOOR.defaultBlockState()); step(USE,-1,0,10); step(0);
        scene(0,Items.DIAMOND_PICKAXE,Items.AIR,0);
        put(at.below(),Blocks.STONE.defaultBlockState());
        step(ATTACK|LEFT,-1,0,11); step(LEFT,-1,0,19); step(0);
        for (int mode=0;mode<3;mode++) for (var liquid : List.of(Blocks.WATER,Blocks.LAVA)) {
            scene(mode,Items.BUCKET,Items.AIR,0);
            put(at,liquid.defaultBlockState()); step(USE); step(0);
            scene(mode,liquid==Blocks.WATER?Items.WATER_BUCKET:Items.LAVA_BUCKET,Items.AIR,0);
            put(at,Blocks.STONE.defaultBlockState()); step(USE); step(0);
        }
        System.out.println("ticks "+frames);
    }
    // SCRIPTS

    public static void main(String[] args) throws Exception {
        try {
            Path dir = Path.of(args.length == 0 ? "build/interaction" : args[0]);
            Files.createDirectories(dir);
            setup();
            shapes();
            rules();
            try (var out = new PrintWriter(Files.newBufferedWriter(dir.resolve("ticks.tsv")))) {
                log = out;
                tags(BuiltInRegistries.BLOCK);
                tags(BuiltInRegistries.ITEM);
                tags(BuiltInRegistries.ENTITY_TYPE);
                tags(BuiltInRegistries.FLUID);
                transformers();
                rays();
                scripts();
                log.print("Z "+frames+"\n");
                if (out.checkError()) throw new IOException("ticks.tsv");
            } finally {
                Menus.write(dir);
            }
            System.exit(0);
        } catch (Throwable t) { t.printStackTrace(); System.exit(1); }
    }

    static class Menus {
        static RecipeAccess recipes;
        static ClientboundUpdateRecipesPacket sync;
        static final HexFormat hex = HexFormat.of();
        static final Random rng = new Random(2630615);
        static final List<ItemStack> defaults = new ArrayList<>();
        static PrintWriter trace;
        static int clicks;

        static void setup() {
            GameProtocols.CLIENTBOUND_TEMPLATE.details().listPackets(ids::put);
            var key = net.minecraft.core.registries.Registries.BANNER_PATTERN;
            if (access.lookup(key).isEmpty()) {
                var patterns = new MappedRegistry<>(key, com.mojang.serialization.Lifecycle.stable());
                lookup.lookupOrThrow(key).listElements().forEach(h -> Registry.register(patterns, h.key(), h.value()));
                var all = new ArrayList<Registry<?>>();
                access.registries().forEach(r -> all.add(r.value()));
                all.add(patterns);
                access = new RegistryAccess.ImmutableRegistryAccess(all).freeze();
            }
        }

        static void loadRecipes() {
            // 서버가 보내는 속성 집합과 돌 절단기 표시만 클라이언트에 남긴다.
            var packs = ServerPacksSource.createVanillaTrustedRepository();
            packs.reload();
            packs.setSelected(List.of("vanilla"));
            var context = new ArrayList<>(access.listRegistries().toList());
            lookup.listRegistries().filter(r -> access.lookup(r.key()).isEmpty()).forEach(context::add);
            var data = net.minecraft.resources.RegistryDataLoader.RELOADABLE_REGISTRIES.stream()
                    .filter(d -> d.key().equals(net.minecraft.core.registries.Registries.RECIPE)).toList();
            RecipeManager manager;
            try (var resources = new MultiPackResourceManager(PackType.SERVER_DATA, packs.openAllSelected())) {
                var source = net.minecraft.resources.RegistryDataLoader.load(resources, context, data, Runnable::run).join();
                manager = new RecipeManager(source);
            }
            manager.finalizeRecipeLoading(FeatureFlags.VANILLA_SET);
            var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), access);
            try {
                ClientboundUpdateRecipesPacket.STREAM_CODEC.encode(buf, new ClientboundUpdateRecipesPacket(
                        manager.getSynchronizedItemProperties(), manager.getSynchronizedStonecutterRecipes()));
                sync = ClientboundUpdateRecipesPacket.STREAM_CODEC.decode(buf);
                recipes = new ClientRecipeContainer(sync.itemSets(), sync.stonecutterRecipes());
            } finally { buf.release(); }
        }

        static String allowed(Predicate<ItemStack> accept) {
            var list = new StringJoiner(",");
            int count = 0;
            for (ItemStack s : defaults) if (accept.test(s)) {
                count++;
                list.add(Integer.toString(BuiltInRegistries.ITEM.getId(s.getItem())));
            }
            return count == defaults.size() ? "*" : count == 0 ? "-" : list.toString();
        }

        static void layout(PrintWriter out, MenuType<?> type, String name, AbstractContainerMenu menu) {
            out.print("M\t" + name + "\t" + menu.slots.size() + "\n");
            var stone = new ItemStack(Items.STONE);
            for (Slot s : menu.slots) {
                int inv = s.container == player.getInventory() ? s.getContainerSlot() : -1;
                String accept = s.getClass() == Slot.class ? "*" : allowed(s::mayPlace);
                out.print("S\t" + s.index + "\t" + inv + "\t" + s.getMaxStackSize() + "\t"
                        + (menu.canTakeItemForPickAll(stone, s) ? 1 : 0) + "\t" + (menu.canDragTo(s) ? 1 : 0) + "\t" + accept + "\n");
            }
            var key = type == MenuType.FURNACE ? RecipePropertySet.FURNACE_INPUT :
                    type == MenuType.BLAST_FURNACE ? RecipePropertySet.BLAST_FURNACE_INPUT :
                    type == MenuType.SMOKER ? RecipePropertySet.SMOKER_INPUT : null;
            if (key != null) out.print("Q\t" + allowed(recipes.propertySet(key)::test) + "\n");
            if (type == MenuType.STONECUTTER) out.print("Q\t" + allowed(recipes.stonecutterRecipes()::acceptsInput) + "\n");
        }

        static void incoming(Packet<ClientGamePacketListener> packet) throws Exception {
            trace.print("I\t" + hex.formatHex(encode(packet)) + "\n");
            if (!(packet instanceof ClientboundOpenScreenPacket || packet instanceof ClientboundContainerClosePacket ||
                    packet instanceof ClientboundMountScreenOpenPacket || packet instanceof ClientboundSetEntityDataPacket))
                packet.handle(wire);
        }

        static String snapshot(AbstractContainerMenu menu) {
            var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), access);
            try {
                buf.writeVarInt(menu.containerId).writeVarInt(menu.getStateId());
                var inv = player.getInventory();
                buf.writeVarInt(inv.getSelectedSlot());
                ItemStack.OPTIONAL_STREAM_CODEC.encode(buf, menu.getCarried());
                buf.writeVarInt(menu.slots.size());
                for (Slot s : menu.slots) ItemStack.OPTIONAL_STREAM_CODEC.encode(buf, s.getItem());
                buf.writeVarInt(inv.getContainerSize());
                for (int i = 0; i < inv.getContainerSize(); ++i) ItemStack.OPTIONAL_STREAM_CODEC.encode(buf, inv.getItem(i));
                return io.netty.buffer.ByteBufUtil.hexDump(buf);
            } finally { buf.release(); }
        }

        static void click(int slot, int button, ContainerInput kind) throws Exception {
            var menu = player.containerMenu;
            wire.packets.clear();
            mc.gameMode.handleContainerInput(menu.containerId, slot, button, kind, player);
            if (wire.packets.size() != 1 || !(wire.packets.getFirst() instanceof ServerboundContainerClickPacket p))
                throw new AssertionError(wire.packets);
            trace.print("C\t" + mc.gameMode.getPlayerMode().getId() + "\t" + slot + "\t" + button + "\t" + kind.id() + "\t"
                    + hex.formatHex(encode(p)) + "\t" + snapshot(menu) + "\n");
            clicks++;
        }

        static void cursor(ItemStack stack) throws Exception {
            incoming(new ClientboundSetCursorItemPacket(stack));
        }

        static void put(int slot, ItemStack stack) throws Exception {
            var menu = player.containerMenu;
            int state = rng.nextInt(16384);
            incoming(new ClientboundContainerSetSlotPacket(menu.containerId, state, slot, stack));
        }

        static void drag(int type, int... slots) throws Exception {
            click(-999, AbstractContainerMenu.getQuickcraftMask(0, type), ContainerInput.QUICK_CRAFT);
            for (int slot : slots) click(slot, AbstractContainerMenu.getQuickcraftMask(1, type), ContainerInput.QUICK_CRAFT);
            click(-999, AbstractContainerMenu.getQuickcraftMask(2, type), ContainerInput.QUICK_CRAFT);
        }

        static void tradeState(MerchantMenu menu) {
            trace.print("T\t" + menu.getTraderLevel() + "\t" + menu.getTraderXp() + "\t" + menu.getFutureTraderXp()
                    + "\t" + menu.getOffers().size());
            for (var o : menu.getOffers()) trace.print("\t" + o.getCostA().getCount() + "\t" + o.getUses());
            trace.print("\n");
        }

        static void trade(MerchantMenu menu) throws Exception {
            mc.gameMode.setLocalMode(GameType.SURVIVAL, null);
            var offers = new net.minecraft.world.item.trading.MerchantOffers();
            var first = new net.minecraft.world.item.trading.MerchantOffer(
                    new net.minecraft.world.item.trading.ItemCost(Items.EMERALD, 4), Optional.empty(),
                    new ItemStack(Items.BREAD, 3), 0, 3, 4, .25f, 2);
            first.setSpecialPriceDiff(-1);
            offers.add(first);
            var exact = new net.minecraft.world.item.trading.ItemCost(Items.IRON_PICKAXE)
                    .withComponents(b -> b.expect(DataComponents.DAMAGE, 10));
            offers.add(new net.minecraft.world.item.trading.MerchantOffer(exact,
                    Optional.of(new net.minecraft.world.item.trading.ItemCost(Items.EMERALD, 2)),
                    new ItemStack(Items.GOLD_INGOT, 3), 1, 7, 0));
            var packet = new ClientboundMerchantOffersPacket(menu.containerId, offers, 3, 42, true, true);
            incoming(packet);
            var items = new ArrayList<>(Collections.nCopies(menu.slots.size(), ItemStack.EMPTY));
            items.set(3, new ItemStack(Items.EMERALD, 21));
            items.set(4, new ItemStack(Items.IRON_PICKAXE));
            items.set(5, new ItemStack(Items.IRON_PICKAXE));
            items.get(5).set(DataComponents.DAMAGE, 10);
            items.set(6, new ItemStack(Items.EMERALD, 7));
            incoming(new ClientboundContainerSetContentPacket(menu.containerId, 357, items, ItemStack.EMPTY));
            // 버튼 처리만 호출해 화면을 만들지 않고 선택과 자동 채우기를 함께 검사한다.
            var type = net.minecraft.client.gui.screens.inventory.MerchantScreen.class;
            var screen = empty(type);
            set(net.minecraft.client.gui.screens.Screen.class, screen, "minecraft", mc);
            set(net.minecraft.client.gui.screens.inventory.AbstractContainerScreen.class, screen, "menu", menu);
            var select = type.getDeclaredMethod("selectTrade", int.class);
            select.setAccessible(true);
            for (int i = 0; i < offers.size(); ++i) {
                wire.packets.clear();
                select.invoke(screen, i);
                if (wire.packets.size() != 1 || !(wire.packets.getFirst() instanceof ServerboundSelectTradePacket p))
                    throw new AssertionError(wire.packets);
                trace.print("S\t" + i + "\t" + hex.formatHex(encode(p)) + "\t" + snapshot(menu) + "\n");
                tradeState(menu);
                click(2, 1, ContainerInput.PICKUP);
                click(-999, 0, ContainerInput.PICKUP);
                click(2, 0, ContainerInput.QUICK_MOVE);
                tradeState(menu);
            }
        }

        static void script(MenuType<?> type, AbstractContainerMenu menu) throws Exception {
            var pool = List.of(Items.STONE, Items.EGG, Items.COAL, Items.IRON_INGOT, Items.RAW_IRON, Items.BEEF, Items.PAPER,
                    Items.LAPIS_LAZULI, Items.BLAZE_POWDER, Items.GLASS_BOTTLE, Items.NETHER_WART, Items.BANNER.pick(DyeColor.WHITE), Items.DYE.pick(DyeColor.RED),
                    Items.SHULKER_BOX, Items.SHIELD, Items.IRON_HELMET, Items.DIAMOND_CHESTPLATE, Items.NETHERITE_INGOT,
                    Items.NETHERITE_UPGRADE_SMITHING_TEMPLATE, Items.APPLE, Items.OAK_LOG, Items.STONE);
            mc.gameMode.setLocalMode(GameType.SURVIVAL, null);
            var initial = new ArrayList<ItemStack>();
            var storage = new ArrayList<Integer>();
            var external = new ArrayList<Integer>();
            for (Slot s : menu.slots) {
                if (s.container != player.getInventory()) external.add(s.index);
                else if (s.getContainerSlot() < 36) storage.add(s.index);
                var item = new ItemStack(pool.get(rng.nextInt(pool.size())));
                item.setCount(1 + rng.nextInt(s.getMaxStackSize(item)));
                initial.add(s.mayPlace(item) && rng.nextBoolean() ? item : ItemStack.EMPTY);
            }
            int state = rng.nextInt(16384);
            incoming(new ClientboundContainerSetContentPacket(menu.containerId, state, initial, ItemStack.EMPTY));
            int held = rng.nextInt(9);
            incoming(new ClientboundSetHeldSlotPacket(held));
            var shield = new ItemStack(Items.SHIELD);
            incoming(new ClientboundSetPlayerInventoryPacket(40, shield));
            if (type == MenuType.CRAFTER_3x3) {
                incoming(new ClientboundContainerSetDataPacket(menu.containerId, 2, 1));
            }
            if (type == MenuType.CRAFTING) {
                Item[] ingredients = {Items.MILK_BUCKET, Items.MILK_BUCKET, Items.MILK_BUCKET, Items.SUGAR, Items.EGG,
                        Items.SUGAR, Items.WHEAT, Items.WHEAT, Items.WHEAT};
                for (int i = 0; i < 9; i++) put(i+1, new ItemStack(ingredients[i]));
                put(0, new ItemStack(Items.CAKE));
                click(0, 0, ContainerInput.QUICK_MOVE);
            }
            int a = storage.isEmpty() ? 0 : storage.getFirst();
            var tool = new ItemStack(Items.IRON_PICKAXE);
            tool.set(DataComponents.DAMAGE, 10);
            put(a, tool);
            click(a, 0, ContainerInput.PICKUP);
            click(a, 1, ContainerInput.PICKUP);
            click(a, 40, ContainerInput.SWAP);
            click(a, 0, ContainerInput.THROW);
            put(a, ItemStack.EMPTY);
            cursor(new ItemStack(Items.STONE, 31));
            if (storage.isEmpty()) drag(1, a);
            else {
                put(a+1, ItemStack.EMPTY);
                put(a+2, new ItemStack(Items.STONE, 62));
                drag(0, a, a+1, a+2);
            }
            click(a, 1, ContainerInput.PICKUP);
            click(a, 0, ContainerInput.PICKUP);
            cursor(new ItemStack(Items.STONE, 5));
            put(a, ItemStack.EMPTY);
            click(a, 1, ContainerInput.PICKUP_ALL);
            click(-999, 1, ContainerInput.PICKUP);
            click(-999, 0, ContainerInput.PICKUP);
            if (!storage.isEmpty()) {
                Item sample = type == MenuType.SMOKER ? Items.BEEF : type == MenuType.BLAST_FURNACE || type == MenuType.FURNACE ? Items.RAW_IRON :
                        type == MenuType.BEACON ? Items.IRON_INGOT : type == MenuType.BREWING_STAND ? Items.BLAZE_POWDER :
                        type == MenuType.SMITHING ? Items.NETHERITE_UPGRADE_SMITHING_TEMPLATE : type == MenuType.ENCHANTMENT ? Items.LAPIS_LAZULI :
                        type == MenuType.CARTOGRAPHY_TABLE ? Items.PAPER : type == MenuType.LOOM ? Items.BANNER.pick(DyeColor.WHITE) :
                        type == null ? Items.IRON_HELMET : Items.STONE;
                put(a, new ItemStack(sample));
                click(a, 0, ContainerInput.QUICK_MOVE);
            }
            int n = menu.slots.size();
            for (int i = 0; i < 64; ++i) {
                if (i == 32) {
                    mc.gameMode.setLocalMode(GameType.CREATIVE, GameType.SURVIVAL);
                    cursor(ItemStack.EMPTY);
                    put(a, new ItemStack(Items.STONE, 3));
                    click(a, 2, ContainerInput.CLONE);
                    drag(2, a, (a + 1) % n, (a + 2) % n);
                }
                int slot = !external.isEmpty() && rng.nextInt(3) == 0 ? external.get(rng.nextInt(external.size())) : rng.nextInt(n);
                int b = rng.nextInt(2);
                switch (rng.nextInt(10)) {
                    case 0,1,2 -> click(slot, b, ContainerInput.PICKUP);
                    case 3,4 -> click(slot, b, ContainerInput.QUICK_MOVE);
                    case 5 -> click(slot, rng.nextInt(5) == 0 ? 40 : rng.nextInt(9), ContainerInput.SWAP);
                    case 6 -> click(slot, 2, ContainerInput.CLONE);
                    case 7 -> click(slot, b, ContainerInput.THROW);
                    case 8 -> drag(b, slot, rng.nextInt(n), rng.nextInt(n));
                    case 9 -> click(slot, b, ContainerInput.PICKUP_ALL);
                }
            }
            if (menu instanceof MerchantMenu merchant) trade(merchant);
            if (type == MenuType.ANVIL) {
                put(1, ItemStack.EMPTY);
                var damaged = new ItemStack(Items.IRON_PICKAXE);
                damaged.set(DataComponents.DAMAGE, 68);
                put(0, damaged);
                cursor(new ItemStack(Items.IRON_INGOT, 4));
                click(1, 0, ContainerInput.PICKUP);
                click(2, 0, ContainerInput.QUICK_MOVE);
            }
            if (type == MenuType.GENERIC_9x1) {
                cursor(new ItemStack(Items.BUNDLE));
                put(a, new ItemStack(Items.STONE, 5));
                click(a, 0, ContainerInput.PICKUP);
                click(a, 1, ContainerInput.PICKUP);
                cursor(ItemStack.EMPTY);
                put(a, ItemStack.EMPTY);
            }
        }

        static void mount(int id, EntityType<?> type, int columns) throws Exception {
            var mob = type.create(world, new EntitySpawnRequest(EntitySpawnReason.LOAD, true));
            mob.setId(4300 + id);
            var pack = new SimpleContainer(AbstractMountInventoryMenu.getInventorySize(columns));
            AbstractMountInventoryMenu menu;
            if (mob instanceof net.minecraft.world.entity.animal.equine.AbstractHorse h) {
                h.setTamed(true);
                menu = new HorseInventoryMenu(id, player.getInventory(), pack, h, columns);
            } else {
                var n = (net.minecraft.world.entity.animal.nautilus.AbstractNautilus)mob;
                n.setTame(true, false);
                menu = new NautilusInventoryMenu(id, player.getInventory(), pack, n, columns);
            }
            trace.print("H\t" + BuiltInRegistries.ENTITY_TYPE.getKey(type) + "\t" + mob.getId() + "\n");
            incoming(new ClientboundSetEntityDataPacket(mob.getId(), mob.getEntityData().getNonDefaultValues()));
            incoming(new ClientboundMountScreenOpenPacket(id, columns, mob.getId()));
            player.containerMenu = menu;
            script(null, menu);
            cursor(ItemStack.EMPTY);
            int first = menu.slots.size() - 36;
            put(first, new ItemStack(Items.SADDLE));
            click(first, 0, ContainerInput.QUICK_MOVE);
            put(first, new ItemStack(type == EntityTypes.NAUTILUS ? Items.IRON_NAUTILUS_ARMOR : Items.IRON_HORSE_ARMOR));
            click(first, 0, ContainerInput.QUICK_MOVE);
            incoming(new ClientboundContainerClosePacket(id));
            player.containerMenu = player.inventoryMenu;
        }

        static void action(String op, int arg, int x, int y, int z) throws Exception {
            wire.packets.clear();
            var opt = mc.options;
            var syncSlot = method(MultiPlayerGameMode.class, "ensureHasSentCarriedItem");
            switch (op) {
                case "select", "selectSync", "drop", "swap" -> {
                    ((Harness)mc).ctrl = op.equals("drop") && arg != 0;
                    var key = op.equals("drop") ? opt.keyDrop : op.equals("swap") ? opt.keySwapOffhand : opt.keyHotbarSlots[arg];
                    set(KeyMapping.class, key, "clickCount", 1);
                    method(Minecraft.class, "handleKeybinds").invoke(mc);
                    if (op.equals("selectSync")) syncSlot.invoke(mc.gameMode);
                }
                case "sync" -> syncSlot.invoke(mc.gameMode);
                case "block" -> mc.gameMode.handlePickItemFromBlock(new BlockPos(x,y,z), arg != 0);
                case "entity" -> mc.gameMode.handlePickItemFromEntity(new Player(x), arg != 0);
                default -> throw new AssertionError(op);
            }
            var sent = new StringJoiner(",").setEmptyValue("-");
            for (var p : wire.packets) sent.add(hex.formatHex(encode(p)));
            trace.print("X\t" + op + "\t" + arg + "\t" + x + "\t" + y + "\t" + z + "\t" + sent + "\t" + snapshot(player.inventoryMenu) + "\n");
        }

        static void hotbar() throws Exception {
            mc.gameMode.setLocalMode(GameType.SURVIVAL, null);
            mc.options.keyAttack.setDown(false);
            mc.options.keyUse.setDown(false);
            var items = new ArrayList<>(Collections.nCopies(player.inventoryMenu.slots.size(), ItemStack.EMPTY));
            items.set(42, new ItemStack(Items.STONE, 19));
            incoming(new ClientboundContainerSetContentPacket(0, 563, items, ItemStack.EMPTY));
            incoming(new ClientboundSetHeldSlotPacket(8));
            incoming(new ClientboundSetPlayerInventoryPacket(40, new ItemStack(Items.SHIELD)));
            action("sync", 0, 0, 0, 0);
            action("selectSync", 2, 0, 0, 0);
            action("selectSync", 2, 0, 0, 0);
            action("select", 6, 0, 0, 0);
            action("swap", 0, 0, 0, 0);
            action("drop", 0, 0, 0, 0);
            action("drop", 1, 0, 0, 0);
            action("drop", 0, 0, 0, 0);
            incoming(new ClientboundSetCursorItemPacket(new ItemStack(Items.ENDER_PEARL, 3)));
            incoming(new ClientboundContainerSetSlotPacket(0, 13008, 42, new ItemStack(Items.EGG, 8)));
            incoming(new ClientboundContainerSetSlotPacket(98, 123, 42, ItemStack.EMPTY));
            action("block", 0, 8, 64, 1024);
            action("block", 1, -12345, -47, -203);
            action("entity", 0, 314, 0, 0);
            action("entity", 1, 161003, 0, 0);
            var group = net.minecraft.resources.Identifier.parse("test:shared");
            var use = new net.minecraft.world.item.component.UseCooldown(.65f, Optional.of(group));
            for (int i = 0; i < 3; ++i) {
                var stack = new ItemStack(i == 1 ? Items.STONE : Items.ENDER_PEARL);
                if (i < 2) stack.set(DataComponents.USE_COOLDOWN, use);
                incoming(new ClientboundSetPlayerInventoryPacket(i, stack));
            }
            var pearl = BuiltInRegistries.ITEM.getKey(Items.ENDER_PEARL);
            incoming(new ClientboundCooldownPacket(group, 13));
            incoming(new ClientboundCooldownPacket(pearl, 4));
            for (int tick = 0; tick < 16; ++tick) {
                if (tick == 6) incoming(new ClientboundCooldownPacket(pearl, 17));
                if (tick == 10) incoming(new ClientboundCooldownPacket(pearl, 0));
                var times = player.getCooldowns();
                for (int i = 0; i < 3; ++i) {
                    var stack = player.getInventory().getItem(i);
                    for (float a : new float[]{0, .33f, .5f}) {
                        int value = Float.floatToRawIntBits(times.getCooldownPercent(stack, a));
                        trace.print("K\t" + tick + "\t" + i + "\t" + a + "\t" + value + "\t" + (times.isOnCooldown(stack) ? 1 : 0) + "\n");
                    }
                }
                times.tick();
                trace.print("Y\n");
            }
        }

        static void write(Path dir) throws Exception {
            loadRecipes();
            set(Minecraft.class, mc, "packetProcessor", new PacketProcessor(Thread.currentThread()));
            set(ClientPacketListener.class.getSuperclass(), wire, "minecraft", mc);
            mc.gameMode = new MultiPlayerGameMode(mc, wire);
            mc.player = player = new Player(1);
            var definitions = new StringWriter();
            var out = new PrintWriter(definitions);
            try (var log = new PrintWriter(Files.newBufferedWriter(dir.resolve("menus.tsv")))) {
                trace = log;
                incoming(sync);
                hotbar();
                for (Item item : BuiltInRegistries.ITEM) {
                    if (item != Items.AIR) defaults.add(item.getDefaultInstance());
                    if (item.getCraftingRemainder() != null) {
                        var stack = item.getCraftingRemainder().create();
                        out.print("R\t" + BuiltInRegistries.ITEM.getId(item) + "\t" + BuiltInRegistries.ITEM.getId(stack.getItem()) + "\t" + stack.getCount() + "\n");
                    }
                }
                var types = BuiltInRegistries.MENU;
                for (int id = 0; id <= types.size(); ++id) {
                    MenuType<?> type = id == 0 ? null : types.byId(id - 1);
                    String name = id == 0 ? "minecraft:player" : types.getKey(type).toString();
                    var menu = type == null ? player.inventoryMenu : type.create(id, player.getInventory());
                    player.containerMenu = menu;
                    layout(out, type, name, menu);
                    trace.print("M\t" + name + "\n");
                    if (type != null) incoming(new ClientboundOpenScreenPacket(id, type, net.minecraft.network.chat.Component.literal(name)));
                    script(type, menu);
                    if (type != null) incoming(new ClientboundContainerClosePacket(id));
                    player.containerMenu = player.inventoryMenu;
                }
                mount(101, EntityTypes.HORSE, 0);
                mount(102, EntityTypes.DONKEY, 5);
                mount(103, EntityTypes.NAUTILUS, 0);
                trace.print("E\t" + (types.size() + 4) + "\t" + clicks + "\n");
                if (trace.checkError()) throw new IOException("menus.tsv");
                System.out.println("메뉴 " + (types.size() + 1) + "종 및 탈것 3종 " + clicks + "클릭");
            }
            Files.writeString(Path.of("data/interaction_menus.tsv"), definitions.toString());
        }
    }
}
