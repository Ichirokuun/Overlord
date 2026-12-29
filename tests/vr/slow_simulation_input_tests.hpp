#pragma once
#include "component/vr/gameplay/controller_firing.hpp"
#include "component/vr/gameplay/controller_locomotion.hpp"
#include "component/vr/gameplay/support_grip.hpp"
#include "component/vr/gameplay/hand_interaction/core.hpp"

template<class Check> void slow_simulation_input_tests(Check check)
{
	using namespace vr::controller_input;
	using namespace vr::gameplay::weapons;
	frame f{};const auto start=clock::now();f.sequence=f.reference_generation=f.continuity_generation=1;
	f.focused=true;f.sampled_at=start;
	for(int h=0;h<2;++h){f.grip[h].valid=f.aim[h].valid=true;f.trigger[h].active=f.squeeze[h].active=true;f.trigger[h].generation=f.squeeze[h].generation=1;}
	trigger_policy fire;hold owner{49,1,hand::right,hand::none,hold_source::engine_default,1};
	check(!fire.consume(f,owner,true,true,start),"slow-simulation firing first arms on neutral");
	vr::gameplay::hand_interaction::input_history gestures;gestures.update(f,true,start);
	support_grip support;support.consume(f,owner,1,true,.01f,.1f,.2f,start);
	for(int tick=1;tick<=60;++tick)
	{
		auto next=f;next.sequence++;next.sampled_at=start+std::chrono::milliseconds(tick*10);
		if(tick==10){next.trigger[1].down=next.squeeze[0].down=true;++next.trigger[1].presses;++next.squeeze[0].presses;}
		check(!producer_discontinuity(f,next),"continuous tracked samples do not depend on consumer frequency");f=next;
		if(tick%20==0)
		{
			check(fire.consume(f,owner,true,true,f.sampled_at),"fresh held trigger survives 200ms simulation cadence");
			check(support.consume(f,owner,1,true,.01f,.1f,.2f,f.sampled_at)==hand::left,"support hand acquires and retains its grip at slow cadence");
			gestures.update(f,true,f.sampled_at);
			const auto grip=gestures.get(hand::left,vr::gameplay::hand_interaction::button::grip);
			check(grip.armed && grip.down && (tick!=20 || grip.press),"slow server retains grip intent and its new-press edge");
		}
	}
	gestures.update(f,true,f.sampled_at+std::chrono::milliseconds(151));
	check(!gestures.get(hand::left,vr::gameplay::hand_interaction::button::grip).armed,"repeated sequence cannot retain a grip after tracking becomes stale");
	++f.continuity_generation;++f.sequence;f.sampled_at+=std::chrono::milliseconds(10);
	check(!fire.consume(f,owner,true,true,f.sampled_at),"producer/context discontinuity still requires trigger release");
	gestures.update(f,true,f.sampled_at);
	check(!gestures.get(hand::left,vr::gameplay::hand_interaction::button::grip).armed,"context epoch cancels old grip arming");
	f.trigger[1].down=false;fire.consume(f,owner,true,true,f.sampled_at);
	f.trigger[1].down=true;++f.trigger[1].presses;
	check(fire.consume(f,owner,true,true,f.sampled_at),"new press works after neutral rearming");
	check(!fire.consume(f,owner,true,true,f.sampled_at+std::chrono::milliseconds(151)),"real stale tracking is rejected even with a continuous generation");
	auto bad=f;bad.focused=false;check(producer_discontinuity(f,bad),"focus loss is recorded by producer");
	bad=f;bad.aim[0].valid=false;check(producer_discontinuity(f,bad),"lost hand tracking is recorded even between server polls");
	bad=f;bad.sampled_at+=std::chrono::milliseconds(151);check(producer_discontinuity(f,bad),"actual producer gap is recorded");
	{
		// Elapsed time ends motion history, but not what the player holds.
		frame before;before.sequence=1;before.reference_generation=1;before.focused=true;before.sampled_at=start;
		for(unsigned h=0;h<2;++h)before.grip[h].valid=before.aim[h].valid=true;
		auto after=before;++after.sequence;after.sampled_at+=std::chrono::milliseconds(3200);
		check(producer_discontinuity(before,after) && !producer_retention_discontinuity(before,after),"a stall ends motion history only");
		auto quick=after;quick.sampled_at=start+std::chrono::milliseconds(11);
		check(!producer_discontinuity(before,quick) && !producer_retention_discontinuity(before,quick),"ordinary samples continue");
		for(int n=0;n<6;++n)
		{
			auto lost=after;
			switch(n){case 0:lost.focused=false;break;case 1:++lost.reference_generation;break;case 2:lost.grip[0].valid=false;break;
				case 3:lost.aim[1].valid=false;break;case 4:lost.sequence=0;break;case 5:lost.orientation_settling=true;break;}
			check(producer_discontinuity(before,lost) && producer_retention_discontinuity(before,lost),"focus, tracking or recentering ends both");
		}
	}
	// Loading a new area can stall a frame for seconds.
	for(const auto stall:{std::chrono::milliseconds(151),std::chrono::milliseconds(3200)})
	{
		using std::chrono::milliseconds;
		auto at=start;const auto step=milliseconds(10);
		digital_sampler held;held.sample(true,false,at);auto before=held.sample(true,true,at+=step);
		auto after=held.sample(true,true,at+=stall);
		check(after.down && after.generation==before.generation && after.presses==before.presses && after.releases==before.releases,"a button held through a stall stays held");
		after=held.sample(true,false,at+=stall);
		check(!after.down && after.generation==before.generation && after.releases==before.releases+1,"a release during a stall is delivered once");
		after=held.sample(true,true,at+=stall);
		check(after.generation!=before.generation,"a press during a stall is not trusted");
		before=after;held.sample(false,false,at+=step);after=held.sample(true,true,at+=step);
		check(after.generation!=before.generation,"lost input still ends a held button");
		analog_latch light;light.sample({true,.6f,analog_source::value},value_button,at);
		check(light.sample({true,.5f,analog_source::value},value_button,at+stall),"a light grip stays closed through a stall");
		check(!light.sample({true,.4f,analog_source::value},value_button,at+stall*2),"an opened grip is noticed after a stall");
		for(const bool frozen:{false,true})
		{
			// Frozen: the game kept running with old input. Otherwise nothing ran.
			locomotion walk;frame stick{};stick.focused=stick.move_active=stick.turn_active=true;stick.sequence=stick.reference_generation=stick.retention_generation=1;
			const auto run=[&](bool fresh=true){if(fresh){++stick.sequence;stick.sampled_at=at;}return walk.consume(stick,true,.2f,{},at);};
			run();at+=step;stick.move={0,1};
			check(run().forward==1,"stick moves before the stall");
			if(frozen)for(int n=0;n<4;++n){at+=milliseconds(151);check(!run(false).active,"old input moves nothing");}
			else at+=stall;
			check(run().forward==1,"walking continues after a stall without recentring the stick");
			++stick.retention_generation;at+=step;
			check(run().forward==1,"a briefly hidden hand does not stop walking");
			at+=stall;++stick.retention_generation;
			check(!run().active,"focus or tracking lost during a stall still needs a neutral stick");
			at+=step;stick.move={};run();at+=step;stick.move={0,1};
			check(run().forward==1,"a neutral stick walks again");
		}
	}
	consumer_continuity legacy;f.continuity_generation=0;
	legacy.update(f,start);check(legacy.update(f,start+std::chrono::milliseconds(200)),"unannotated synthetic/legacy inputs retain conservative gap handling");
}
