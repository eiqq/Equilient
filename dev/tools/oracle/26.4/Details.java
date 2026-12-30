// dev/tools/oracle.sh Details [leashes waypoints objects spawn_ids teams weather mips transient moving outline aim predicates]
import java.io.*;
import java.lang.reflect.*;
import java.nio.file.*;
import java.util.*;
import com.mojang.authlib.GameProfile;
import com.mojang.renderpearl.api.device.*;
import com.mojang.blaze3d.platform.NativeImage;
import com.mojang.blaze3d.vertex.PoseStack;
import net.minecraft.client.renderer.GameRenderer;
import net.minecraft.client.renderer.LevelRenderer;
import net.minecraft.client.renderer.SubmitNodeCollector;
import net.minecraft.client.renderer.state.level.*;
import net.minecraft.client.renderer.texture.TextureProviderMipped2d;
import net.minecraft.client.renderer.texture.MipmapGenerator;
import net.minecraft.client.renderer.texture.MipmapStrategy;
import io.netty.buffer.Unpooled;
import net.minecraft.SharedConstants;
import net.minecraft.client.Minecraft;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.player.*;
import net.minecraft.client.renderer.entity.EntityRenderer;
import net.minecraft.client.renderer.entity.EntityRenderDispatcher;
import net.minecraft.client.renderer.entity.state.EntityRenderState;
import net.minecraft.core.*;
import net.minecraft.core.component.DataComponentInitializers;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.protocol.game.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.util.RandomSource;
import net.minecraft.world.Difficulty;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.damagesource.DamageSources;
import net.minecraft.world.entity.*;
import net.minecraft.world.flag.FeatureFlags;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.biome.*;
import net.minecraft.world.phys.*;
import net.minecraft.world.scores.*;

@SuppressWarnings({"unchecked","rawtypes","deprecation","removal"})
public class Details {
    static Field field(Object o, String k) throws Exception {
        for (Class<?> t = o instanceof Class<?> c ? c : o.getClass(); t != null; t = t.getSuperclass()) {
            try {
                var f = t.getDeclaredField(k);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {}
        }
        throw new NoSuchFieldException(k);
    }
    static Object get(Object o, String k) throws Exception { return field(o,k).get(o); }
    static void set(Object o, String k, Object v) throws Exception { field(o,k).set(o,v); }
    static <T> T blank(Class<T> t) throws Exception {
        var u = Class.forName("sun.misc.Unsafe");
        return t.cast(u.getMethod("allocateInstance",Class.class).invoke(get(u,"theUnsafe"),t));
    }
    static Entity create(EntityType type, ClientLevel world) throws Exception {
        var e = ((EntityType.EntityFactory)get(type,"factory")).create(type,world);
        return e == null ? new RemotePlayer(world,new GameProfile(new UUID(0,23),"test")) : e;
    }
    static RegistryAccess.Frozen registries;
    static ClientLevel level;
    static Minecraft mc;
    static final BlockPos POS = new BlockPos(1,65,2);
    static class TestLevel extends ClientLevel {
        TestLevel() { super(null,null,null,null,0,0,null,0); }
        BlockState state;
        BlockEntity be;
        BlockEntity second;
        BlockState other;
        Entity cat;
        int obstacles;
        Holder<Biome> biome;
        public boolean hasChunk(int x, int z) { return true; }
        public int getMinY() { return -64; }
        public int getHeight() { return 384; }
        public long getGameTime() { return 1000; }
        public BlockState getBlockState(BlockPos p) {
            if (other!=null && POS.east().equals(p)) return other;
            if (((obstacles&1)!=0 && POS.above().equals(p)) || ((obstacles&2)!=0 && POS.east().above().equals(p))) return Blocks.STONE.defaultBlockState();
            return POS.equals(p) && state != null ? state : Blocks.AIR.defaultBlockState();
        }
        public BlockEntity getBlockEntity(BlockPos p) { return POS.equals(p) ? be : POS.east().equals(p) ? second : null; }
        public Holder<Biome> getBiome(BlockPos p) { return biome; }
        public <T extends Entity> List<T> getEntitiesOfClass(Class<T> t,AABB box) {
            return t.isInstance(cat) && box.intersects(cat.getBoundingBox()) ? List.of(t.cast(cat)) : List.of();
        }
        public net.minecraft.world.level.lighting.LevelLightEngine getLightEngine() { return net.minecraft.world.level.lighting.LevelLightEngine.EMPTY; }
        public net.minecraft.world.level.CardinalLighting cardinalLighting() { return net.minecraft.world.level.CardinalLighting.DEFAULT; }
    }
    static <T> Registry<T> registry(HolderLookup.RegistryLookup<T> src) {
        var r = new MappedRegistry<T>((net.minecraft.resources.ResourceKey)src.key(),src.registryLifecycle());
        src.listElements().forEach(h -> Registry.register(r,h.key(),h.value()));
        return r.freeze();
    }
    static List<Biome> biomes;
    static void setup() throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var info = new DeviceInfo("details","","",true,"Vulkan",1f,
            new DeviceLimits(16,64,16384,1L<<32,1<<20,1<<20,1<<27),new DeviceFeatures(false,true,true,true,true,true,true,true,true),
            Set.of(),new HintsAndWorkarounds(false,false,false,false),DeviceType.DISCRETE);
        set(com.mojang.blaze3d.systems.RenderSystem.class,"DEVICE",
            Proxy.newProxyInstance(Details.class.getClassLoader(),new Class<?>[]{GpuDevice.class},(p,m,a)-> {
                if(m.getName().equals("getDeviceInfo")) return info;
                throw new UnsupportedOperationException(m.toString());
            }));
        var lookup = VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(DataComponentInitializers.PendingComponents::apply);
        var builtins = RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY);
        List<Registry<?>> regs = new ArrayList<>();
        builtins.registries().forEach(r -> regs.add(r.value()));
        for (var r : lookup.listRegistries().toList()) {
            String key = r.key().identifier().getPath();
            if(key.endsWith("variant") || key.endsWith("archetype") || key.equals("damage_type") || key.equals("worldgen/biome")
                 || key.equals("enchantment") || key.equals("painting_variant") || key.equals("wolf_sound_variant")) regs.add(registry(r));
        }
        registries = new RegistryAccess.ImmutableRegistryAccess(regs).freeze();
        var table = registries.lookupOrThrow(net.minecraft.core.registries.Registries.BIOME);
        biomes = table.stream().toList();
        Stubs.fill();
        mc = blank(Minecraft.class);
        set(Minecraft.class,"instance",mc);
        var world = blank(TestLevel.class);
        world.biome = table.getOrThrow(Biomes.PLAINS);
        mc.level = level = world;
        var conn = blank(ClientPacketListener.class);
        set(conn,"enabledFeatures",FeatureFlags.VANILLA_SET);
        set(conn,"scoreboard",new Scoreboard());
        set(conn,"minecraft",mc);
        set(conn,"level",world);
        var data = new ClientLevel.ClientLevelData(Difficulty.NORMAL,false,false);
        set(level,"registryAccess",registries);
        set(level,"isClientSide",true);
        set(level,"minecraft",mc);
        set(level,"random",RandomSource.create(1));
        set(level,"levelData",data);
        set(level,"clientLevelData",data);
        set(level,"connection",conn);
        set(level,"damageSources",new DamageSources(registries));
        set(level,"environmentAttributes",EnvironmentAttributeSystem.builder().build());
        set(level,"worldBorder",new net.minecraft.world.level.border.WorldBorder());
    }
    static class Local extends LocalPlayer {
        Local() { super(null,null,null,null,null,null,false,null,null); }
        PlayerTeam team;
        net.minecraft.world.item.ItemStack hand;
        public net.minecraft.world.item.ItemStack getMainHandItem() { return hand; }
        boolean spectator, local, pushable;
        public PlayerTeam getTeam() { return team; }
        public boolean isSpectator() { return spectator; }
        public boolean isLocalPlayer() { return local; }
        public boolean isPushable() { return pushable; }
    }
    static void teams(PrintWriter out) throws Exception {
        var a = blank(Local.class);
        var b = blank(Local.class);
        set(a,"level",level);
        var board = new Scoreboard();
        var red = board.addPlayerTeam("red");
        var blue = board.addPlayerTeam("blue");
        for (int i=-1;i<4;i++) for(int j=-1;j<4;j++) for(int same=0;same<2;same++) {
            if(same==1 && (i!=j || i<0)) continue;
            a.team = i<0 ? null : red;
            b.team = j<0 ? null : same==1 ? red : blue;
            if(i>=0) red.setCollisionRule(Team.CollisionRule.values()[i]);
            if(j>=0) blue.setCollisionRule(Team.CollisionRule.values()[j]);
            var test = EntitySelector.pushableBy(a);
            for(int f=0;f<8;f++) {
                b.local=(f&1)!=0; b.pushable=(f&2)!=0; b.spectator=(f&4)!=0;
                out.println(i+"\t"+j+"\t"+same+"\t"+f+"\t"+(test.test(b)?1:0));
            }
        }
    }
    static void weather(PrintWriter out) throws Exception {
        var getTemp = Biome.class.getDeclaredMethod("getTemperature",BlockPos.class,int.class);
        getTemp.setAccessible(true);
        var r = new Random(3906);
        for (var b : biomes) {
            var c = get(b,"climateSettings");
            boolean frozen = get(c,"temperatureModifier")==Biome.TemperatureModifier.FROZEN;
            for(int i=0;i<64;i++) {
                int k = i%3==0 ? 30000000 : 300;
                int x=r.nextInt(-k,k), z=r.nextInt(-k,k), sea=i%4==0 ? -23 : 63;
                int y=sea+17+(i<32 ? i-2 : r.nextInt(0,340));
                var pos=new BlockPos(x,y,z);
                float t=(float)getTemp.invoke(b,pos,sea);
                out.println(b.getBaseTemperature()+"\t"+(frozen?1:0)+"\t"+(b.hasPrecipitation()?1:0)+"\t"+x+"\t"+y+"\t"+z+"\t"+sea+"\t"+Float.floatToIntBits(t)+"\t"+b.getPrecipitationAt(pos,sea).ordinal());
            }
        }
    }
    static void mips(PrintWriter out) throws Exception {
        var name=net.minecraft.resources.Identifier.withDefaultNamespace("textures/misc/forcefield.png");
        var tex=blank(TextureProviderMipped2d.class);
        set(tex,"maxMipLevel",get(net.minecraft.client.renderer.WorldBorderRenderer.class,"FORCEFIELD_MIP_LEVEL"));
        var clamp=TextureProviderMipped2d.class.getDeclaredMethod("clampMipLevel",int.class,int.class);
        clamp.setAccessible(true);
        for(int i=0;i<6;i++) {
            var im=i==0 ? NativeImage.read(Files.readAllBytes(Path.of("dev/ref/vanilla/assets/minecraft/textures/misc/forcefield.png"))) :
                new NativeImage(new int[]{0,16,48,10,32,11}[i],new int[]{0,32,16,6,32,8}[i],false);
            int w=im.getWidth(),h=im.getHeight();
            if(i>0) for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
                int a = i==1 ? 255 : i==2 ? 127 : i==3 ? 0 : (x*23+y*37)&255;
                im.setPixel(x,y,a<<24|(x*1234+y*828367)&0xffffff);
            }
            var all=MipmapGenerator.generateMipLevels(name,new NativeImage[]{im},(int)clamp.invoke(tex,w,h),MipmapStrategy.AUTO,0f,im.computeTransparency());
            out.print(i+"\t"+w+"\t"+h+"\t"+all.length);
            for(var img:all) {
                out.print("\t"+Arrays.hashCode(img.getPixelsABGR()));
                img.close();
            }
            out.println();
        }
    }
    static void outline(PrintWriter out) throws Exception {
        var area=(TestLevel)level;
        var hit = new BlockHitResult(Vec3.atCenterOf(POS),Direction.UP,POS,false);
        for(var s:Block.BLOCK_STATE_REGISTRY) {
            area.state=s;
            area.be=s.getBlock() instanceof EntityBlock b ? b.newBlockEntity(POS,s) : null;
            boolean chest=s.getBlock() instanceof ChestBlock;
            int d=chest && s.getValue(ChestBlock.TYPE)!=net.minecraft.world.level.block.state.properties.ChestType.SINGLE ? ChestBlock.getConnectedDirection(s).ordinal() : -1;
            out.println(Block.getId(s)+"\t"+(s.showAsInteractableInSpectatorMode(level,POS,hit)?1:0)+"\t"+(s.isRedstoneConductor(level,POS)?1:0)+"\t"+(chest?1:0)+"\t"+d);
        }
        area.state=null;
        area.be=null;
    }
    static void aim(PrintWriter out) throws Exception {
        var area=(TestLevel)level;
        var gr=blank(GameRenderer.class);
        var cam=new net.minecraft.client.Camera();
        var p=blank(Local.class);
        var hud=blank(net.minecraft.client.gui.Hud.class);
        var abilities=new net.minecraft.world.entity.player.Abilities();
        set(p,"abilities",abilities);
        set(gr,"minecraft",mc);
        set(gr,"mainCamera",cam);
        set(gr,"renderBlockOutline",true);
        set(mc,"gameRenderer",gr);
        set(mc,"gui",blank(net.minecraft.client.gui.Gui.class));
        set(mc.gui,"hud",hud);
        set(cam,"entity",p);
        mc.hitResult=new BlockHitResult(Vec3.atCenterOf(POS),Direction.UP,POS,false);
        mc.gameMode=blank(MultiPlayerGameMode.class);
        var check=GameRenderer.class.getDeclaredMethod("shouldRenderBlockOutline");
        check.setAccessible(true);
        var pred = new net.minecraft.world.item.AdventureModePredicate(List.of(net.minecraft.advancements.predicates.BlockPredicate.Builder.block()
                    .of(BuiltInRegistries.BLOCK,Blocks.STONE).build()));
        for (int mode=0;mode<4;mode++) for(int hide=0;hide<2;hide++) for(var block:List.of(Blocks.STONE,Blocks.BARREL,Blocks.CRAFTING_TABLE,Blocks.END_PORTAL,Blocks.DIRT))
            for(int held=0;held<4;held++) {
                var s=area.state=block.defaultBlockState();
                area.be=block instanceof EntityBlock b ? b.newBlockEntity(POS,s) : null;
                set(mc.gameMode,"localPlayerMode",net.minecraft.world.level.GameType.byId(mode));
                abilities.mayBuild=mode<=1;
                set(hud,"isHidden",hide!=0);
                p.hand=held==0 ? net.minecraft.world.item.ItemStack.EMPTY : new net.minecraft.world.item.ItemStack(net.minecraft.world.item.Items.STICK);
                if(held==2) p.hand.set(net.minecraft.core.component.DataComponents.CAN_BREAK,pred);
                if(held==3) p.hand.set(net.minecraft.core.component.DataComponents.CAN_PLACE_ON,pred);
                out.println("A\t"+mode+"\t"+hide+"\t"+Block.getId(s)+"\t"+held+"\t"+((boolean)check.invoke(gr)?1:0));
            }
        area.state=null;
        area.be=null;
        var renderer=blank(LevelRenderer.class);
        set(renderer,"gameRenderer",gr);
        var state=new net.minecraft.client.renderer.state.GameRenderState();
        set(gr,"gameRenderState",state);
        state.windowRenderState.appropriateLineWidth=3.5f;
        var rs=state.levelRenderState;
        rs.cameraRenderState.pos=Vec3.ZERO;
        var submit=LevelRenderer.class.getDeclaredMethod("submitBlockOutline",PoseStack.class,SubmitNodeCollector.class,LevelRenderState.class);
        submit.setAccessible(true);
        var sink=Proxy.newProxyInstance(Details.class.getClassLoader(),new Class<?>[]{SubmitNodeCollector.class},(o,m,a)->{
            if(!m.getName().equals("submitShapeOutline")) throw new AssertionError(m);
            var t=(net.minecraft.client.renderer.rendertype.RenderType)a[2];
            out.println("L\t"+(rs.blockOutlineRenderState.highContrast()?1:0)+"\t"+(state.optionsRenderState.improvedTransparency?1:0)+"\t"+
                "pipeline/"+OldNames.pipeline(t)+"\t"+a[3]+"\t"+a[4]+"\t"+((boolean)a[5]?1:0));
            return null;
        });
        for(int f=0;f<8;f++) {
            state.optionsRenderState.improvedTransparency=(f&2)!=0;
            rs.blockOutlineRenderState=new BlockOutlineRenderState(POS,(f&4)!=0,(f&1)!=0,net.minecraft.world.phys.shapes.Shapes.block());
            submit.invoke(renderer,new PoseStack(),sink,rs);
        }
    }
    static void transientData(PrintWriter out) throws Exception {
        var renderer=blank(LevelRenderer.class);
        set(mc,"levelRenderer",renderer);
        set(renderer,"transientBlocks",new it.unimi.dsi.fastutil.longs.Long2ObjectLinkedOpenHashMap<>());
        set(renderer,"transientBlockRemovalQueue",new java.util.concurrent.LinkedBlockingQueue<>());
        var extractor=blank(net.minecraft.client.renderer.extract.LevelExtractor.class);
        set(extractor,"levelRenderer",renderer);
        set(extractor,"level",level);
        set(extractor,"transientBlockQueue",new ArrayDeque<>());
        var drain=extractor.getClass().getDeclaredMethod("drainTransientBlockQueue");
        drain.setAccessible(true);
        var submit=LevelRenderer.class.getDeclaredMethod("submitTransientBlocks",PoseStack.class,SubmitNodeCollector.class,LevelRenderState.class);
        submit.setAccessible(true);
        var rs=new LevelRenderState();
        rs.cameraRenderState.pos=new Vec3(2.25,65.375,-3.625);
        var sink=Proxy.newProxyInstance(Details.class.getClassLoader(),new Class<?>[]{SubmitNodeCollector.class},(o,m,a)->{
            if(!m.getName().equals("submitMovingBlock")) throw new AssertionError(m);
            var b=(net.minecraft.client.renderer.block.MovingBlockRenderState)a[1];
            var mat=((PoseStack)a[0]).last().pose();
            if(!b.randomSeedPos.equals(b.blockPos) || (int)a[2]!=0 || !b.getBlockState(b.blockPos.above()).isAir()) throw new AssertionError();
            out.print("\t"+b.blockPos.asLong()+" "+Block.getId(b.blockState)+" "+mat.m30()+" "+mat.m31()+" "+mat.m32());
            return null;
        });
        long[] now={0};
        var old=get(net.minecraft.util.Util.class,"timeSource");
        net.minecraft.util.Util.setTimeSource(()->now[0]);
        try {
            class Steps {
                void add(int tick,BlockPos p,Block block) {
                    var packet=new ClientboundAddTransientBlockPacket(p,block.defaultBlockState());
                    var buf=new RegistryFriendlyByteBuf(Unpooled.buffer(),registries);
                    ClientboundAddTransientBlockPacket.STREAM_CODEC.encode(buf,packet);
                    out.println("P\t"+tick+"\t"+io.netty.buffer.ByteBufUtil.hexDump(buf));
                    var pkt=ClientboundAddTransientBlockPacket.STREAM_CODEC.decode(buf);
                    buf.release();
                    extractor.queueTransientBlock(new net.minecraft.client.renderer.extract.TransientBlock(pkt.getPos(),pkt.getBlockState(),
                        net.minecraft.client.renderer.extract.TransientBlock.DEFAULT_TIME_TO_LIVE,tick));
                }
                void remove(int tick,BlockPos p) {
                    long node=SectionPos.asLong(p);
                    out.println("R\t"+node+"\t"+tick);
                    renderer.removeTransientBlocksInSection(node,tick);
                }
                void frame(int ms) throws Exception {
                    now[0]=ms*1000000L;
                    drain.invoke(extractor);
                    out.print("F\t"+ms);
                    submit.invoke(renderer,new PoseStack(),sink,rs);
                    out.println();
                }
            }
            var steps=new Steps();
            BlockPos b=POS.east(), c=POS.offset(-20,-32,-30);
            steps.add(100,POS,Blocks.SAND); steps.add(101,b,Blocks.GRAVEL); steps.add(102,c,Blocks.RED_SAND);
            steps.frame(10); steps.remove(99,POS); steps.frame(11); steps.remove(100,POS); steps.frame(12);
            steps.add(13000000,b,Blocks.GLASS); steps.remove(1000000,c); steps.frame(14);
            steps.frame(1009); steps.frame(1010); steps.frame(1013); steps.frame(1014);
            steps.add(1100000000,POS,Blocks.ANVIL); steps.frame(1800); steps.frame(2799); steps.frame(2800);
        } finally { set(net.minecraft.util.Util.class,"timeSource",old); }
    }
    static void moving(PrintWriter out) {
        var types = List.of(net.minecraft.client.renderer.rendertype.RenderTypes.solidMovingBlock(),
                net.minecraft.client.renderer.rendertype.RenderTypes.cutoutMovingBlock(),
                net.minecraft.client.renderer.rendertype.RenderTypes.translucentMovingBlock());
        for (var t : types) out.println("T\tpipeline/"+OldNames.pipeline(t)+"\t"+OldNames.of(t).getVertexFormatBinding(0).getVertexSize()+"\t"+(t.sortOnUpload()?1:0));
        var view = new net.minecraft.client.renderer.block.MovingBlockRenderState() {
            public int getBrightness(net.minecraft.world.level.LightLayer layer, BlockPos p) {
                return (layer == net.minecraft.world.level.LightLayer.SKY ? p.getX()+2*p.getY()+5*p.getZ() : 3*p.getY()-4*p.getX()-p.getZ()) & 15;
            }
        };
        var lighter=new net.minecraft.client.renderer.block.BlockModelLighter();
        for (var block : List.of(Blocks.SAND,Blocks.ANVIL,Blocks.OAK_SLAB,Blocks.GLASS,Blocks.GLOWSTONE))
            for (int shape=0;shape<3;shape++) for (Direction d:Direction.values()) for (int smooth=0;smooth<=1;smooth++) {
                var s=view.blockState=block.defaultBlockState();
                if(smooth!=0 && s.getLightEmission()!=0) continue;
                float a=shape==0?0:.1875f,b=shape==0?1:.875f,c=shape==2?.5f:(d.ordinal()&1);
                var v=new org.joml.Vector3f[4];
                for(int i=0;i<4;i++) {
                    float u=i<2 ? a:b,w=i%2==0 ? a:b;
                    v[i]=switch(d.getAxis()) {
                        case X -> new org.joml.Vector3f(c,u,w);
                        case Y -> new org.joml.Vector3f(w,c,u);
                        case Z -> new org.joml.Vector3f(u,w,c);
                    };
                }
                var info=new net.minecraft.client.resources.model.geometry.BakedQuad.MaterialInfo(null,null,null,null,null,-1,null,0);
                var quad=new net.minecraft.client.resources.model.geometry.BakedQuad(v[0],v[1],v[2],v[3],0,0,0,0,d,info);
                var instance=new com.mojang.blaze3d.vertex.QuadInstance();
                if(smooth!=0) lighter.prepareQuadAmbientOcclusion(view,s,BlockPos.ZERO,quad,instance);
                else lighter.prepareQuadFlat(view,s,BlockPos.ZERO,-1,quad,instance);
                out.print("Q\t"+Block.getId(s)+"\t"+d.ordinal()+"\t"+smooth);
                for (int i=0;i<4;i++) out.print("\t"+v[i].x+" "+v[i].y+" "+v[i].z+" "+net.minecraft.util.ARGB.scaleRGB(instance.getColor(),instance.getBrightness(i))+" "+instance.getLightCoords(i));
                out.println();
            }
    }
    static void predicates(PrintWriter out) throws Exception {
        var area=(TestLevel)level;
        var hit=new BlockHitResult(Vec3.atCenterOf(POS),Direction.UP,POS,false);
        var cat=(net.minecraft.world.entity.animal.feline.Cat)create(EntityTypes.CAT,level);
        for(int kind=0;kind<3;kind++) {
            var block=kind==0?Blocks.CHEST:kind==1?Blocks.TRAPPED_CHEST:Blocks.COPPER_CHEST.weathering().unaffected();
            var chest=block.defaultBlockState().setValue(ChestBlock.FACING,Direction.NORTH);
            for(int pair=0;pair<3;pair++) {
                area.state=pair==0?chest:chest.setValue(ChestBlock.TYPE,net.minecraft.world.level.block.state.properties.ChestType.LEFT);
                area.be=((EntityBlock)block).newBlockEntity(POS,area.state);
                area.other=pair!=2?Blocks.AIR.defaultBlockState():chest.setValue(ChestBlock.TYPE,net.minecraft.world.level.block.state.properties.ChestType.RIGHT);
                area.second=pair!=2?null:((EntityBlock)block).newBlockEntity(POS.east(),area.other);
                for(int flags=0;flags<8;flags++) {
                    area.obstacles=flags<4?flags:0;
                    area.cat=flags<4 ? null : cat;
                    cat.setInSittingPose(flags>=5);
                    if(area.cat!=null) cat.setBoundingBox(new AABB(POS.east(Math.max(0,flags-5)).above()));
                    out.println("C\t"+Block.getId(area.state)+"\t"+Block.getId(area.other)+"\t"+flags+"\t"+
                            (area.state.showAsInteractableInSpectatorMode(level,POS,hit)?1:0));
                }
            }
        }
        area.other=null; area.second=null; area.obstacles=0; area.cat=null;
        var ops=registries.createSerializationContext(net.minecraft.nbt.NbtOps.INSTANCE);
        for(var b:List.of(Blocks.BARREL,Blocks.WHEAT,Blocks.STONE,Blocks.DIRT,Blocks.OAK_STAIRS)) {
            area.state=b.defaultBlockState();
            area.be=b instanceof EntityBlock eb?eb.newBlockEntity(POS,area.state):null;
            for(String snbt:List.of("{blocks:['minecraft:stone','minecraft:dirt']}","{blocks:'minecraft:barrel',state:{open:'false'}}",
                    "{state:{facing:{min:'north',max:'west'}}}","{state:{age:{min:'0',max:'7'}}}","{state:{age:'+00'}}",
                    "{state:{age:{min:'2'}}}","{state:{open:{min:'true'}}}","{nbt:{x:1,y:65,z:2}}","{nbt:{x:2}}",
                    "{nbt:{id:'minecraft:barrel'}}","{state:{half:'bottom'}}")) {
                var tag=net.minecraft.nbt.TagParser.parseCompoundFully(snbt);
                var predicate=net.minecraft.world.item.AdventureModePredicate.CODEC.parse(ops,tag).getOrThrow();
                boolean expected=predicate.test(new net.minecraft.world.level.block.state.pattern.BlockInWorld(level,POS,false));
                out.println("B\t"+Block.getId(area.state)+"\t"+(expected?1:0)+"\t"+tag);
            }
        }
        area.state=null; area.be=null;
    }
    interface Write { void run(PrintWriter out) throws Exception; }
    static Set<String> only;
    static int failed;
    static void save(String name, Write body) {
        if(!only.isEmpty() && !only.contains(name)) return;
        try {
            set(Minecraft.class,"instance",mc);
            var s = new StringWriter();
            try(var out = new PrintWriter(s)) { body.run(out); }
            String data=s.toString().replace("\r","");
            Files.writeString(Path.of("data/detail_"+name+".tsv"),data);
            System.out.println(name+" "+data.lines().count());
        } catch(Throwable t) { t.printStackTrace(); failed++; }
    }
    public static void main(String[] args) throws Exception {
        setup();
        only = Set.of(args);
        save("teams",Details::teams);
        save("weather",Details::weather);
        save("spawn_ids", out -> {
            for(var g:net.minecraft.world.entity.animal.panda.Panda.Gene.values()) out.println("G(\""+g.getSerializedName()+"\",\t"+g.getId()+")");
            for(var p:net.minecraft.world.entity.player.PlayerModelPart.values()) out.println("L(\""+p.getSerializedName()+"\",\t"+p.getMask()+")");
        });
        save("mips",Details::mips);
        save("outline",Details::outline);
        save("aim",Details::aim);
        save("predicates",Details::predicates);
        save("transient",Details::transientData);
        save("moving",Details::moving);
        save("leashes",LeashOracle::run);
        save("objects",ObjectOracle::run);
        save("waypoints",WaypointOracle::run);
        if(failed>0) throw new AssertionError(failed);
    }

    static class LeashOracle {
        static class MapLevel extends ClientLevel {
            MapLevel() { super(null,null,null,null,0,0,null,0); }
            Entity held;
            public Entity getEntity(int id) { return id==302 ? held : null; }
            public boolean isClientSide() { return true; }
            public long getGameTime() { return 1000; }
            public int getBrightness(net.minecraft.world.level.LightLayer layer,net.minecraft.core.BlockPos p) {
                return (layer==net.minecraft.world.level.LightLayer.SKY ? p.getX()+3*p.getY()-p.getZ() : 3*p.getZ()+p.getY()-p.getX()) & 15;
            }
        }
        static class Renderer extends EntityRenderer<Entity,EntityRenderState> {
            Renderer() { super(null); }
            public EntityRenderState createRenderState() { return new EntityRenderState(); }
            protected int getBlockLightLevel(Entity e,net.minecraft.core.BlockPos p) {
                var special = glowing.get(e.getType());
                if (special==null) return super.getBlockLightLevel(e,p);
                return (special.getPackedLightCoords(e,0.375f)>>4)&15;
            }
        }
        static class Dispatcher extends EntityRenderDispatcher {
            Dispatcher() { super(null,null,null,null,null,null,null,null,null,null,null); }
            public <T extends Entity> EntityRenderer<? super T,?> getRenderer(T e) { return renderer; }
        }
        static final java.util.Map<EntityType<?>,EntityRenderer> glowing=new java.util.HashMap<>();
        static MapLevel world;
        static Renderer renderer;
        static java.io.PrintWriter writer;
        static Entity make(EntityType<?> type) throws Exception {
            var e=create(type,level);
            set(e,"level",world);
            return e;
        }
        static String wire(Entity source,Entity dest) {
            var b=new net.minecraft.network.FriendlyByteBuf(io.netty.buffer.Unpooled.buffer());
            var p=new net.minecraft.network.protocol.game.ClientboundSetEntityLinkPacket(source,dest);
            net.minecraft.network.protocol.game.ClientboundSetEntityLinkPacket.STREAM_CODEC.encode(b,p);
            String s=io.netty.buffer.ByteBufUtil.hexDump(b);
            b.release();
            return s;
        }
        static String point(net.minecraft.world.phys.Vec3 v){ return "\t"+v.x+"\t"+v.y+"\t"+v.z; }
        static String quad(net.minecraft.world.phys.Vec3[] q) {
            if(q==null)return "\t0\t0\t0\t0";
            double mid=Math.rint((q[0].z+q[1].z)*5e6)/1e7, depth=Math.rint((q[0].z-q[1].z)*5e6)/1e7;
            return "\t"+mid+"\t"+depth+"\t"+q[2].x+"\t"+q[0].y;
        }
        static int id(Entity e) { return net.minecraft.core.registries.BuiltInRegistries.ENTITY_TYPE.getId(e.getType()); }
        static void table(Entity e) throws Exception {
            var dims=get(e,"dimensions");
            float eye=e.getEyeHeight();
            set(e,"dimensions",net.minecraft.world.entity.EntityDimensions.scalable(1,1));
            set(e,"eyeHeight",1f);
            String row="T\t"+id(e)+"\t"+EntityType.getKey(e.getType())+"\t"+(e.fireImmune()?1:0);
            if(e instanceof net.minecraft.world.entity.Leashable l) {
                var a=l.getLeashOffset();
                set(e,"eyeHeight",0.7f);
                var scaled=l.getLeashOffset();
                set(e,"eyeHeight",0f);
                int flags=1 | (l.getLeashOffset().y!=a.y?2:0) | (e instanceof net.minecraft.world.entity.LivingEntity?4:0)
                    | ((float)a.z!=a.z || (float)scaled.y!=scaled.y?8:0);
                row+="\t"+flags+"\t"+a.y+"\t"+a.z+quad(l.supportQuadLeash()?l.getQuadLeashOffsets():null);
            } else row+="\t0\t0\t0"+quad(null);
            writer.print(row+quad(e.supportQuadLeashAsHolder()?e.getQuadLeashHolderOffsets():null)+"\n");
            set(e,"dimensions",dims);
            set(e,"eyeHeight",eye);
        }
        static void sample(Entity e,Entity h,int mode,int changed) throws Exception {
            e.setId(301); h.setId(302);
            e.xo=-2.25; e.yo=63.5; e.zo=1.25; e.setPosRaw(-0.5,64.25,2.75);
            h.xo=4.5; h.yo=69.375; h.zo=-3.5; h.setPosRaw(5.5,70.375,-1.5);
            h.setBoundingBox(h.getDimensions(h.getPose()).makeBoundingBox(h.position()));
            e.yRotO=27; e.setYRot(59); h.yRotO=-38; h.setYRot(-25); h.xRotO=-21; h.setXRot(5);
            if(e instanceof net.minecraft.world.entity.LivingEntity l){l.yBodyRotO=-154;l.yBodyRot=52;}
            if(h instanceof net.minecraft.world.entity.LivingEntity l){l.yBodyRotO=88;l.yBodyRot=123;}
            var leash=(net.minecraft.world.entity.Leashable)e;
            world.held=null;
            leash.setDelayedLeashHolderId(h.getId());
            if(leash.getLeashHolder()!=null)throw new AssertionError();
            world.held=h;
            var st=renderer.createRenderState();
            renderer.extractRenderState(e,st,0.375f);
            String s="S\t"+id(e)+"\t"+id(h)+"\t"+mode+"\t"+changed+"\t"+st.leashStates.size();
            for(var line:st.leashStates)s+=point(line.offset)+point(line.end)+"\t"+(line.startBlockLight<<4|line.startSkyLight<<20)
                +"\t"+(line.endBlockLight<<4|line.endSkyLight<<20)+"\t"+(line.slack?1:0);
            writer.print(s+"\n");
        }
        static void run(java.io.PrintWriter out) throws Exception {
            writer=out;
            world=blank(MapLevel.class);
            set(world,"damageSources",level.damageSources());
            set(world,"registryAccess",registries);
            set(world,"connection",get(level,"connection"));
            renderer=blank(Renderer.class);
            set(renderer,"entityRenderDispatcher",blank(Dispatcher.class));
            var old=net.minecraft.client.Minecraft.getInstance();
            var mc=blank(net.minecraft.client.Minecraft.class);
            set(net.minecraft.client.Minecraft.class,"instance",mc);
            try {
                glowing.put(EntityTypes.ALLAY,blank(net.minecraft.client.renderer.entity.AllayRenderer.class));
                glowing.put(EntityTypes.BLAZE,blank(net.minecraft.client.renderer.entity.BlazeRenderer.class));
                glowing.put(EntityTypes.GLOW_SQUID,blank(net.minecraft.client.renderer.entity.GlowSquidRenderer.class));
                glowing.put(EntityTypes.VEX,blank(net.minecraft.client.renderer.entity.VexRenderer.class));
                glowing.put(EntityTypes.WITHER,blank(net.minecraft.client.renderer.entity.WitherBossRenderer.class));
                glowing.put(EntityTypes.MAGMA_CUBE,blank(net.minecraft.client.renderer.entity.MagmaCubeRenderer.class));
                var knot=make(EntityTypes.LEASH_KNOT);
                var happy=make(EntityTypes.HAPPY_GHAST);
                var ghast=make(EntityTypes.GHAST);
                var cow=make(EntityTypes.COW);
                cow.setId(301); knot.setId(302);
                out.print("P\t"+wire(cow,knot)+"\t"+wire(cow,null)+"\n");
                for(var type:net.minecraft.core.registries.BuiltInRegistries.ENTITY_TYPE) {
                    var e=make(type);
                    table(e);
                    if(e instanceof net.minecraft.world.entity.Leashable l) {
                        sample(e,knot,0,0);
                        if(l.supportQuadLeash()) { sample(e,happy,0,0); sample(e,ghast,0,0); }
                    }
                }
                for(var t:java.util.List.of(EntityTypes.VILLAGER,EntityTypes.WANDERING_TRADER,EntityTypes.ALLAY,EntityTypes.WOLF))
                    sample(cow,make(t),0,0);
                var player=(net.minecraft.world.entity.Avatar)make(EntityTypes.PLAYER);
                sample(cow,player,0,0);
                player.setMainArm(net.minecraft.world.entity.HumanoidArm.LEFT);
                sample(cow,player,1,0);
                var options=blank(net.minecraft.client.Options.class);
                set(options,"cameraType",net.minecraft.client.CameraType.FIRST_PERSON);
                set(mc,"options",options);
                var local=blank(net.minecraft.client.player.LocalPlayer.class);
                for(String k:new String[]{"entityData","level","type","dimensions","eyeHeight","position","blockPosition","chunkPosition","levelCallback"})
                    set(local,k,get(player,k));
                set(local,"minecraft",mc);
                sample(cow,local,2,0);
                player.setMainArm(HumanoidArm.RIGHT);
                sample(cow,local,12,0);
                for(int mode=3;mode<=7;mode++) {
                    var other=(net.minecraft.world.entity.player.Player)make(EntityTypes.PLAYER);
                    other.setPose(switch(mode) {
                        case 3 -> Pose.SWIMMING;
                        case 4 -> Pose.CROUCHING;
                        case 6 -> Pose.SPIN_ATTACK;
                        default -> Pose.FALL_FLYING;
                    });
                    if(mode==5) other.startFallFlying();
                    if(mode==6) other.getEntityData().set((net.minecraft.network.syncher.EntityDataAccessor<Byte>)
                        get(LivingEntity.class,"DATA_LIVING_ENTITY_FLAGS"),(byte)4);
                    other.yHeadRotO=173;
                    other.yHeadRot=-142;
                    other.setDeltaMovement(0.25,-0.125,0.375);
                    sample(cow,other,mode,0);
                }
                cow.setSharedFlagOnFire(true);
                sample(cow,knot,8,0);
                cow.setSharedFlagOnFire(false);
                for(var type:List.of(EntityTypes.CAMEL,EntityTypes.HORSE,EntityTypes.SNIFFER,EntityTypes.LLAMA,EntityTypes.COW)) {
                    var baby=(AgeableMob)make(type);
                    baby.getEntityData().set((net.minecraft.network.syncher.EntityDataAccessor<Boolean>)get(AgeableMob.class,"DATA_BABY_ID"),true);
                    sample(baby,knot,9,0);
                    if(baby.supportQuadLeash()) sample(baby,happy,9,0);
                    var scaled=(LivingEntity)make(type);
                    scaled.getAttribute(net.minecraft.world.entity.ai.attributes.Attributes.SCALE).setBaseValue(1.6875);
                    scaled.refreshDimensions();
                    sample(scaled,knot,11,0);
                }
                var camel=(net.minecraft.world.entity.animal.camel.Camel)make(EntityTypes.CAMEL);
                for(int changed:new int[]{1001,990,957,948,-995,-963,-960}) {
                    camel.resetLastPoseChangeTick(changed);
                    sample(camel,knot,0,changed);
                }
                camel.setPose(Pose.SITTING);
                camel.resetLastPoseChangeTick(-975);
                sample(camel,knot,10,-975);
                sample(camel,happy,10,-975);
            } finally { set(net.minecraft.client.Minecraft.class,"instance",old); }
        }
    }
    static class ObjectOracle {
        static void glyphs(java.io.PrintWriter out) throws Exception {
            var types = net.minecraft.client.gui.font.GlyphRenderTypes.createForColorTexture(net.minecraft.resources.Identifier.withDefaultNamespace("details"));
            var info = blank(net.minecraft.client.renderer.PlayerSkinRenderCache.RenderInfo.class);
            set(info,"glyphRenderTypes",types);
            var sprite = blank(net.minecraft.client.renderer.texture.TextureAtlasSprite.class);
            set(sprite,"u0",.0625f); set(sprite,"u1",.3125f); set(sprite,"v0",.5f); set(sprite,"v1",.875f);
            try (var memory = new com.mojang.blaze3d.vertex.ByteBufferBuilder(4096)) {
                for (int k=0;k<3;k++) for (int s=0;s<2;s++) {
                    var cls = Class.forName("net.minecraft.client.gui.font." + (k==0?"Atlas":"Player") + "GlyphProvider$Instance");
                    var ctor = cls.getDeclaredConstructors()[0];
                    ctor.setAccessible(true);
                    int color=0x8912cba3,shadow=s==0?0:0x89043228;
                    var style=net.minecraft.network.chat.Style.EMPTY;
                    var r=(net.minecraft.client.gui.font.TextRenderable)(k==0?
                        ctor.newInstance(types,null,sprite,1.5f,-2.25f,color,shadow,1f,style):
                        ctor.newInstance((java.util.function.Supplier<?>)()->info,k==2,1.5f,-2.25f,color,shadow,1f,style));
                    for (var mode: net.minecraft.client.gui.Font.DisplayMode.values()) {
                        var type=r.renderType(mode);
                        var b=new com.mojang.blaze3d.vertex.BufferBuilder(memory, com.mojang.renderpearl.api.pipeline.PrimitiveTopology.QUADS,
                            OldNames.of(type).getVertexFormatBinding(0));
                        r.render(new org.joml.Matrix4f().translation(4,-7,10),b,0x900060,false);
                        try (var mesh=b.buildOrThrow()) {
                            byte[] bytes=new byte[mesh.vertexBuffer().remaining()];
                            mesh.vertexBuffer().get(bytes);
                            out.println("G\t"+k+"\t"+s+"\t"+mode.ordinal()+"\tpipeline/"+OldNames.pipeline(type)+"\t"+type.sortOnUpload()+"\t"+java.util.HexFormat.of().formatHex(bytes));
                        }
                    }
                }
            }
        }
        static void spawn(java.io.PrintWriter out,String snbt) throws Exception {
            var tag=net.minecraft.nbt.TagParser.parseCompoundFully("{id:"+snbt+"}");
            var e=java.util.Objects.requireNonNull(net.minecraft.world.entity.EntityType.loadEntityRecursive(tag,level,
                new net.minecraft.world.entity.EntitySpawnRequest(net.minecraft.world.entity.EntitySpawnReason.SPAWNER,true),
                net.minecraft.world.level.BaseSpawner.SET_DISPLAY_ENTITY_ID),snbt);
            var l=(net.minecraft.world.entity.LivingEntity)e;
            out.print("S\t"+tag+"\t"+e.getId()+"\t"+e.getBbWidth()+"\t"+e.getBbHeight()+"\t"+l.isBaby()+"\t"+l.isInvisible()+"\t"+l.getYRot()+"\t"+l.getXRot()+"\t"+l.hurtTime+"\t"+l.deathTime+"\t"+(e.hasCustomName()?e.getCustomName().getString():"-"));
            for (var slot:net.minecraft.world.entity.EquipmentSlot.values()) {
                var stack=l.getItemBySlot(slot);
                if (!stack.isEmpty()) out.print("\t@"+slot.getName()+"="+net.minecraft.core.registries.BuiltInRegistries.ITEM.getKey(stack.getItem())+","+stack.getCount()+","+stack.getDamageValue());
            }
            var values=e.getEntityData().getNonDefaultValues();
            if(values!=null) for(var d:values) {
                if(d.value() instanceof Number n) out.print("\t"+d.id()+"="+n);
                if(d.value() instanceof Boolean b) out.print("\t"+d.id()+"="+(b?1:0));
                if(d.value() instanceof net.minecraft.core.Rotations r) out.print("\t"+d.id()+"="+r.x()+","+r.y()+","+r.z());
            }
            out.println();
        }
        static void run(java.io.PrintWriter out) throws Exception {
            glyphs(out);
            for (int i=0;i<16;i++) spawn(out,"sheep,Color:"+i+"b,Sheared:"+(i%2==0)+",Age:"+(i%3==0?-20:25)+",CustomName:'jeb_'");
            for (int i:new int[]{-1,0,1,3,9,100}) {
                spawn(out,"slime,Size:"+i);
                spawn(out,"magma_cube,Size:"+i);
                spawn(out,"phantom,size:"+i);
            }
            for (String t:new String[]{
                "zombie,IsBaby:true,Rotation:[22f,-35f],LeftHanded:true,NoAI:true,HurtTime:3s,DeathTime:1s,equipment:{mainhand:{id:diamond_sword,components:{damage:39}},offhand:{id:shield},head:{id:iron_helmet},feet:{id:leather_boots}}",
                "skeleton,CustomName:'Dinnerbone',equipment:{chest:{id:golden_chestplate},legs:{id:chainmail_leggings},mainhand:{id:bow}}",
                "armor_stand,Invisible:true,ShowArms:true,Small:true,NoBasePlate:true,Pose:{Head:[32f,4f,0f],LeftArm:[8f,9f,10f]},equipment:{head:{id:pumpkin}}",
                "armor_stand,Marker:true","creeper,powered:true,ignited:true","shulker,Color:8b,Peek:21b",
                "salmon,type:large","salmon,type:small","tropical_fish,Variant:117506305","pufferfish,PuffState:1",
                "pufferfish,PuffState:2","piglin,IsBaby:true","rabbit,RabbitType:3","snow_golem,Pumpkin:false",
                "horse,Variant:257,equipment:{saddle:{id:saddle},body:{id:diamond_horse_armor}}","parrot,Variant:3","bat,BatFlags:1b",
                "wolf,CollarColor:5b","fox,Type:snow,Sleeping:true","zombie,attributes:[{id:scale,base:5.0d}]",
                "sulfur_cube,Size:1,equipment:{body:{id:stone}}","panda,MainGene:brown,HiddenGene:brown",
                "bee,HasNectar:true,HasStung:true","goat,HasLeftHorn:false","wolf,Owner:[I;0,0,0,1],Sitting:true,CollarColor:4b",
                "zombie,Rotation:[30f,8f],FallFlying:true,Health:7f","cow,Age:-10,AgeLocked:true"}) spawn(out,t);
        }
    }
    static class WaypointOracle {
        static class Rider extends net.minecraft.client.player.LocalPlayer implements net.minecraft.world.entity.PlayerRideableJumping {
            boolean mount;
            int cooldown;
            Rider() { super(null, null, null, null, null, null, false, null, null); }
            public net.minecraft.world.entity.PlayerRideableJumping jumpableVehicle() { return mount ? this : null; }
            public boolean canJump() { return true; }
            public int getJumpCooldown() { return cooldown; }
            public void onPlayerJump(int n) {}
            public void handleStartJump(int n) {}
            public void handleStopJump() {}
        }
        static class Area extends ClientLevel {
            Entity target;
            Area() { super(null, null, null, null, 0, 0, null, 0); }
            public Entity getEntity(java.util.UUID id) { return id.equals(other) ? target : null; }
        }
        static class Lens extends net.minecraft.client.Camera {
            void look(float yaw, float pitch) throws Exception {
                setPosition(2.25, 65.75, -3.125);
                setRotation(yaw, pitch);
                set(this, "fov", 70f);
                var m = net.minecraft.client.Camera.class.getDeclaredMethod("setupPerspective", float.class, float.class, float.class, float.class, float.class);
                m.setAccessible(true);
                m.invoke(this, .05f, 512f, 70f, 800f, 600f);
            }
        }
        static final java.util.UUID self = new java.util.UUID(5, 7), other = new java.util.UUID(-2, 88);
        java.io.PrintWriter out;
        Rider p;
        Area area;
        Lens lens = new Lens();
        net.minecraft.client.renderer.GameRenderer renderer;
        net.minecraft.client.waypoints.ClientWaypointManager manager = new net.minecraft.client.waypoints.ClientWaypointManager();
        void send(ClientboundTrackedWaypointPacket packet) {
            var b = new net.minecraft.network.RegistryFriendlyByteBuf(io.netty.buffer.Unpooled.buffer(), registries);
            ClientboundTrackedWaypointPacket.STREAM_CODEC.encode(b, packet);
            String data = io.netty.buffer.ByteBufUtil.hexDump(b);
            ClientboundTrackedWaypointPacket.STREAM_CODEC.decode(b).apply(manager);
            b.release();
            out.println("P\t"+data+"\t"+(manager.hasWaypoints()?1:0));
        }
        void frame(float yaw, float pitch) throws Exception {
            lens.look(yaw, pitch);
            out.println("F\t"+yaw+"\t"+pitch);
            manager.forEachWaypoint(p, w -> {
                if (w.id().left().filter(self::equals).isPresent()) return;
                double a = w.yawAngleToCamera(area, lens, e -> .25f);
                if (a <= -60 || a > 60) return;
                int dir = switch (w.pitchDirectionToCamera(area, renderer, e -> .25f)) { case UP -> 1; case DOWN -> -1; default -> 0; };
                int hash = w.id().map(java.util.UUID::hashCode, String::hashCode);
                out.println("W\t"+hash+"\t"+w.icon().style.identifier()+"\t"+w.icon().color.orElse(0)+"\t"+Double.doubleToLongBits(a)+"\t"+Double.doubleToLongBits(w.distanceSquared(p))+"\t"+dir);
            });
        }
        static void run(java.io.PrintWriter out) throws Exception { new WaypointOracle().test(out); }
        void test(java.io.PrintWriter stream) throws Exception {
            out = stream;
            p = blank(Rider.class);
            area = blank(Area.class);
            renderer = blank(net.minecraft.client.renderer.GameRenderer.class);
            set(renderer, "mainCamera", lens);
            set(p, "position", new net.minecraft.world.phys.Vec3(2,64,-3));
            set(p, "blockPosition", new net.minecraft.core.BlockPos(2,64,-3));
            Rider near = blank(Rider.class);
            area.target = near;
            set(near, "position", new net.minecraft.world.phys.Vec3(1.25,66.75,9.5));
            set(near, "blockPosition", new net.minecraft.core.BlockPos(1,66,9));
            set(near, "eyeHeight", 1.62f);
            near.xo = 2; near.yo = 66; near.zo = 8;
            var game = blank(net.minecraft.client.Minecraft.class);
            game.player = p;
            game.gameMode = blank(net.minecraft.client.multiplayer.MultiPlayerGameMode.class);
            var conn = blank(net.minecraft.client.multiplayer.ClientPacketListener.class);
            set(conn, "waypointManager", manager);
            set(p, "connection", conn);
            var hud = blank(net.minecraft.client.gui.Hud.class);
            set(hud, "minecraft", game);
            var bar = hud.getClass().getDeclaredMethod("nextContextualInfoState");
            bar.setAccessible(true);
            var icon = new net.minecraft.world.waypoints.Waypoint.Icon();
            for (int tracked : new int[]{0,1}) {
                if (tracked == 1) send(ClientboundTrackedWaypointPacket.addWaypointAzimuth(self,icon,0));
                for (var mode : net.minecraft.world.level.GameType.values()) for (int j = 0; j < 4; j++) for (int age : new int[]{99,100}) {
                    set(game.gameMode, "localPlayerMode", mode);
                    p.mount = j != 0;
                    p.cooldown = j == 3 ? 2 : 0;
                    set(p, "jumpRidingScale", j == 2 ? .5f : 0f);
                    p.experienceDisplayStartTick = 0; p.tickCount = age;
                    out.println("B\t"+mode.ordinal()+"\t"+j+"\t"+age+"\t"+bar.invoke(hud));
                }
            }
            set(game.gameMode, "localPlayerMode", net.minecraft.world.level.GameType.SURVIVAL);
            p.mount = false;
            p.experienceDisplayStartTick = Integer.MIN_VALUE;
            for (float progress : new float[]{0,.1f,.1f,.2f,.2f,.4f}) {
                p.tickCount += 55;
                p.setExperienceValues(progress,12,2);
                out.println("X\t"+progress+"\t"+bar.invoke(hud));
            }
            frame(0,0);
            var chunk = new java.util.UUID(1234, -222);
            var style = new net.minecraft.world.waypoints.Waypoint.Icon();
            style.style = net.minecraft.world.waypoints.WaypointStyleAssets.BOWTIE;
            style.color = java.util.Optional.of(0x8fcb20);
            send(ClientboundTrackedWaypointPacket.updateWaypointChunk(chunk, icon, new net.minecraft.world.level.ChunkPos(12,3)));
            send(ClientboundTrackedWaypointPacket.addWaypointChunk(chunk, style, new net.minecraft.world.level.ChunkPos(-2,4)));
            send(ClientboundTrackedWaypointPacket.addWaypointPosition(other, icon, new net.minecraft.core.Vec3i(2,67,10)));
            var name = new net.minecraft.network.RegistryFriendlyByteBuf(io.netty.buffer.Unpooled.buffer(), registries);
            name.writeVarInt(0); name.writeBoolean(false); name.writeUtf("표시📌");
            net.minecraft.world.waypoints.Waypoint.Icon.STREAM_CODEC.encode(name,icon);
            name.writeVarInt(1); name.writeVarInt(5); name.writeVarInt(-224); name.writeVarInt(11);
            send(ClientboundTrackedWaypointPacket.STREAM_CODEC.decode(name));
            name.release();
            for (int i = 1; i <= 24; i++) send(ClientboundTrackedWaypointPacket.addWaypointAzimuth(new java.util.UUID(0,i*17L),icon,(i-12)*.08f));
            frame(0,0); frame(725,35); frame(-30,-90); frame(20,90);
            send(ClientboundTrackedWaypointPacket.updateWaypointAzimuth(new java.util.UUID(0,17),style,.125f));
            send(ClientboundTrackedWaypointPacket.updateWaypointPosition(other, style, new net.minecraft.core.Vec3i(2,68,10)));
            send(ClientboundTrackedWaypointPacket.updateWaypointChunk(chunk, icon, new net.minecraft.world.level.ChunkPos(2,-4)));
            frame(0,36); frame(210,-36);
            send(ClientboundTrackedWaypointPacket.addWaypointPosition(chunk,style,new net.minecraft.core.Vec3i(3,555,30)));
            send(ClientboundTrackedWaypointPacket.removeWaypoint(other));
            send(ClientboundTrackedWaypointPacket.removeWaypoint(new java.util.UUID(0,204)));
            frame(10,0);
        }
    }
}
