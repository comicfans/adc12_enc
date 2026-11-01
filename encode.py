import libstreamvbyte as svb


class Codec:
    def encode(origin: bytearray)->bytearray:
        pass

    def decode(encoded: bytearray)->bytearray:
        pass


class C1(Codec):

    #0 0 => next 6 bit is 12 bit value low 6bit
#
#0 1 => 12 bit value high 6bit
#
#1 0 => next 2 bit represent [-2 ~ +1] delta compared to prev value (offset by -2) => next 2 bit is control bit (4 bit left, 0000->1110 delta[-7,+7], 1111->waste)
#
#1 1 => next 4 bit represent [-8,  +7] delta compared to prev value (offset by -8) => next 2 bit is control bit (2 bit left, 00->10 delta [-1,0,1], 11->waste)
#
    def append_orig(input, i, prev, output)-> [int,int,int]:

        v = input[i]

        if prev:
            delta = v - prev

            if delta >=-8 and delta <8:
                return prev, i

        output.append( (v&0b111111) )
        output.append( ((v&0b111111000000 ) >>6 ) | 0b01000000  )
        return v, i+1,4



    def try_append_2(input, idx, prev, output)-> [int,int]:
        if not prev:
            return prev, idx, None

        v = input[idx]
        delta = v - prev
        if delta < -2 or delta > 1:
            return prev, idx, None


        offset = delta + 2
        assert offset >= 0 and offset <4
        high4 = 0b1000 | offset
        idx+=1

        if idx == len(input):
            output.append( (high4 << 4) | 0b1111 )
            return v, idx, 2

        prev = v
        # 4 bit left ,
        v = input[idx]
        delta = v - prev
        if delta < -7 or delta > 7:
            output.append( (high4 << 4) | 0b1111)
            return prev, idx, 6

        offset = delta + 7
        assert offset >=0 and offset < 15
        output.append( (high4 << 4 | offset  ))
        return v, idx+1, 2

    def try_append_4(input,idx, prev, output) -> [int,int]:
        if not prev:
            return prev, idx, None
        v = input[idx]
        delta = v- prev
        if delta < -8 or delta > 7:
            return prev, idx, None

        offset = delta + 8
        assert offset >=0 and offset < 16
        high6 = 0b110000 | offset

        idx+=1

        if idx == len(input):
            output.append( (high6 << 2 ) | 0b11 )
            return v, idx, 2

        prev = v
        v = input[idx]
        delta = v- prev
        if delta < -1 or delta > 1:
            output.append( (high6 << 2 ) | 0b11 )
            return prev, idx, 4

        offset = delta + 1
        assert offset >= 0 and offset <= 2, offset
        output.append((high6 << 2 ) |offset)
        return v, idx + 1,2

    def encode(origin: bytearray)->bytearray:
        assert all(v >=0 and v < 4096 for v in input)

        output = []
        prev = None

        waste = defaultdict(lambda: defaultdict(lambda:0))

        idx = 0 
        while idx < len(input):
            before = idx
            for func in [try_append_2,try_append_4,append_orig]:     
                prev,idx,w = func(input, idx, prev, output)

                if idx >= len(input):
                    break

                if idx != before:
                    waste[func][w]  += 1
                    break



            assert idx > before, f"prev: {prev}, idx:{idx}, input[idx]:{input[idx] if idx < len(input) else None}"
        return output, waste

    def decode(compressed)->bytearray:
        output = []
        all( v >=0 and v < 256 for v in compressed) 
        idx = 0
        prev = None
        while idx < len(compressed):
            v = compressed[idx]
            control = (0b11000000 & v) >> 6

            if control == 0:
                low6 = v & 0b111111

                idx+=1

                v = compressed[idx]
                control = (0b11000000 & v) >> 6
                assert control == 1, f"control: {control},prev :{prev}, idx:{idx}, v:{v}"
                full12 = (v & 0b111111) <<6 | low6
                output.append(full12)
                idx+=1
                prev = full12
                continue

            assert prev

            if control ==2:
                delta2 = (v & 0b110000) >> 4
                low4 = v& 0b1111
                offset = delta2 -2
                v = prev + offset
                output.append(v)
                prev = v


                if low4==0b1111:
                    idx+=1
                    continue

                offset = low4 - 7
                v = prev + offset
                prev = v
                output.append(v)
                idx+=1
                continue

            assert control == 3
            delta4 = (v& 0b111100) >> 2
            control2 = v& 0b11
            offset = delta4 -8
            v = prev + offset
            output.append(v)
            prev = v

            if control2 == 0b11:
                idx+=1
                continue

            offset = control2 -1
            v = prev + offset
            output.append(v)
            prev = v
            idx+=1



        return output




class Svb(Codec):
    def encode(origin: bytearray)->bytearray:
        return 

    def decode(encoded: bytearray)->bytearray:
        pass


def benchmark (codec: Codec, input: bytearray)-> float :

    encoded = codec.encode(input)

    compressed_size = len(encoded)

    decompressed = codec.decode(encoded)

    assert decompressed == input

    return compressed_size / len(input)


class C2(Codec):



    @staticmethod
    def append_orig(input, i, prev, output)-> [int,int,int]:
    
        v = input[i]
    
        
        output.append( (v&0b111111) )
        output.append( ((v&0b111111000000 ) >>6 ) | 0b01000000  )
        return v, i+1,4

    
    @staticmethod
    def try_append_2_3bit(input, idx, prev, output)-> [int,int]:
        if not prev:
            return prev, idx, 0
    
        next2 = input[idx:(idx+2)].reset_index(drop=True)
        if len(next2) < 2:
            return prev, idx, 0
    
        delta = input[(idx-1):(idx+2)].diff()[1:].reset_index(drop=True)
        assert len(delta) == 2
        # 3 bit, [-4 ~ 3] 
        conjunctive = ((delta >= -4) & (delta < 4)).sum()
        if conjunctive < 2:
            return prev, idx, 0
    
        assert conjunctive == 2
        offset = delta + 4
        assert ((offset >= 0) & (offset < 8)).sum() == 2
        offset = offset.astype(int).to_list()
        output.append(0b10000000 | (offset[0] << 3) | offset[1]  )
            
        return next2[1], idx + 2, 2
    
    
    @staticmethod
    def try_append_3_4bit(input,idx, prev, output) -> [int,int]:
        if not prev:
            return prev, idx, None
        next3 = input[idx:(idx+3)].reset_index(drop=True)
        if len(next3) < 3:
            return prev, idx, None
    
        delta = input[(idx-1):(idx+3)].diff()[1:].reset_index(drop=True)
        assert len(delta) == 3
        # 4 bit, [-8 ~ 7] 
        conjunctive = ((delta >= -8) & (delta < 8)).sum()
        if conjunctive < 3:
            return prev, idx, None
    
        assert conjunctive == 3
        offset = delta + 8
        assert ((offset >= 0) & (offset < 16)).sum() == 3
    
        offset = offset.astype(int).to_list()
        output.append(0b11000000 | (offset[0] << 2) | (offset[1] & 0b11 ))
    
        output.append(0b11000000 |  ((offset[1] & 0b1100 ) << 4) | offset[2])
            
        return next3[2], idx + 3, 4
    
    @staticmethod
    def encode(input):
        assert all(v >=0 and v < 4096 for v in input)
    
        input = pd.Series(input)
        output = []
        prev = None
    
        waste = defaultdict(lambda: defaultdict(lambda:0))
        
        idx = 0 
        while idx < len(input):
            before = idx
            for func in [try_append_2_3bit,try_append_3_4bit,append_orig]:     
                prev,idx,w = func(input, idx, prev, output)
               
                
                if idx != before:
                    waste[func][w]  += 1
                    break
    
                if idx >= len(input):
                    break
    
               
    
            assert idx > before, f"prev: {prev}, idx:{idx}, input[idx]:{input[idx] if idx < len(input) else None}"
        return output, waste
              



def main():
    pass


if __name__ == "__main__":
    main()

